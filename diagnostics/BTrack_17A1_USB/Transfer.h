#pragma once

// Teensy 4.1 и тестовый Mac работают в little endian.
struct Request {
  char op[4];
  uint32_t offset, length, crc;
  bool is(const char *tag) const { return memcmp(op, tag, 4) == 0; }
};
static_assert(sizeof(Request) == 16, "BT17A.1 header");

static uint32_t crc32Block(const uint8_t *data, size_t length, uint32_t previous = 0) {
  uint32_t c = ~previous;
  // Slicing-by-4, остаток до трёх байт обрабатывается отдельно.
  while (length >= 4) {
    uint32_t word;
    memcpy(&word, data, sizeof(word));
    c ^= word;
    c = crcTable[3][c & 255] ^ crcTable[2][(c >> 8) & 255] ^
        crcTable[1][(c >> 16) & 255] ^ crcTable[0][c >> 24];
    data += 4;
    length -= 4;
  }
  for (size_t i = 0; i < length; ++i)
    c = crcTable[0][(c ^ data[i]) & 255] ^ (c >> 8);
  return ~c;
}

class Transfer {
  FsFile &file;
  const uint32_t size;
  uint32_t received = 0, valid = 0, returned = 0;
  uint32_t peakWriteUs = 0, totalWriteUs = 0, syncUs = 0;
  uint32_t lastPut = 0, lastGet = 0;

  size_t cursor = 0, queued = 0;
  uint32_t prefetched = 0;

  size_t receive(void *target, size_t length) {
    size_t n = min(length, queued - cursor);
    if (n) {
      memcpy(target, ahead + cursor, n);
      cursor += n;
    }
    if (n == length) return n;
    return n + Serial.readBytes((char *)target + n, length - n);
  }

  // Забираем только уже принятые USB-пакеты между записями на SD.
  // В этот момент Mac вправе отправлять не более одного нового запроса.
  const char *writeBatch(uint32_t bytes) {
    if (cursor != queued) return "QUEUE";
    cursor = queued = 0;
    uint32_t start = micros();
    for (uint32_t pos = 0; pos < bytes;) {
      // FIFO SDIO продолжает последовательную запись между вызовами.
      // Возвращаемся к USB каждые четыре сектора, пока ждём следующий запрос.
      bool filling = received < size && queued < sizeof(ahead);
      uint32_t n = min(filling ? 2048u : 32768u, bytes - pos);
      if (file.write(batch + pos, n) != n) return "SD_WRITE";
      pos += n;
      if (filling) {
        // Ядро Teensy 4 возвращает фактическое число байт без ожидания.
        // Здесь нельзя ждать недостающие данные даже при ненулевом available().
        size_t room = min(size_t(4096), sizeof(ahead) - queued);
        queued += usb_serial_read(ahead + queued, room);
      }
    }
    prefetched += queued;
    uint32_t elapsed = micros() - start;
    totalWriteUs += elapsed;
    if (elapsed > peakWriteUs) peakWriteUs = elapsed;
    return nullptr;
  }

  // Отправитель ждёт ответа на один запрос. При повреждении заголовка
  // выбрасываем хвост до паузы на линии, не разбирая байты файла как команды.
  void rejectHeader() {
    cursor = queued = 0;
    uint32_t first = millis(), last = first;
    while (Serial && millis() - last < 40 && millis() - first < 1000) {
      if (Serial.available()) {
        Serial.clear();
        last = millis();
      }
    }
    Serial.print("NAK HEADER\n");
  }

  // Четыре независимых CRC. При повторе Mac передаёт только слоты из маски.
  const char *put(const Request &r) {
    uint32_t checks[4];
    uint32_t bytes = min(uint32_t(sizeof(batch)), size - r.offset);
    uint32_t full = (1u << ((bytes + blockBytes - 1) / blockBytes)) - 1;
    uint32_t mask = r.length;  // для PUT4 это маска слотов
    if (!mask || (mask & ~full) ||
        receive(checks, sizeof(checks)) != sizeof(checks) ||
        crc32Block((uint8_t *)checks, sizeof(checks),
                   crc32Block((const uint8_t *)&r, 12)) != r.crc) {
      rejectHeader();
      return nullptr;
    }
    uint32_t group = crc32Block((uint8_t *)checks, sizeof(checks));
    bool replay = r.offset != received;
    if (replay && (valid || r.offset + bytes != received || lastPut != group)) return "OFFSET";
    if (valid && lastPut != group) return "CHANGED";
    lastPut = group;
    valid &= ~mask;
    bool shortRead = false;
    for (unsigned i = 0; i < 4 && !shortRead; ++i) {
      if (!(mask & (1u << i))) continue;
      uint32_t pos = i * blockBytes;
      uint32_t left = min(blockBytes, bytes - pos);
      uint32_t crc = 0;
      // Пока считаем CRC порции, контроллер USB принимает следующие пакеты.
      while (left) {
        uint32_t n = min(left, uint32_t(4096));
        if (receive(batch + pos, n) != n) {
          shortRead = true;
          break;
        }
        crc = crc32Block(batch + pos, n, crc);
        pos += n;
        left -= n;
      }
      if (!shortRead && crc == checks[i]) valid |= 1u << i;
    }
    if (replay) {
      // Первая запись уже подтверждена картой. Повторно её не выполняем.
      valid = 0;
      return acknowledge();
    }
    if (valid != full) {
      Serial.printf("NAK %lu %lu %s\n", (unsigned long)received,
                    (unsigned long)(full & ~valid), shortRead ? "SHORT" : "CRC");
      return nullptr;
    }
    received += bytes;
    valid = 0;
    // ACK означает приём в RAM. Только STORED подтверждает запись всего файла.
    if (received < size) acknowledge();
    const char *error = writeBatch(bytes);
    if (error || received < size) return error;
    if (received == size) {
      uint32_t start = micros();
      if (!file.sync() || !file.close()) return "SD_SYNC";
      syncUs = micros() - start;
    }
    return acknowledge();
  }

  const char *acknowledge() {
    if (received == size) {
      Serial.printf("STORED %lu %08lX %lu %lu %lu %lu\n", (unsigned long)size,
                    (unsigned long)lastPut, (unsigned long)peakWriteUs, (unsigned long)syncUs,
                    (unsigned long)prefetched, (unsigned long)totalWriteUs);
    } else {
      Serial.printf("ACK %lu %08lX\n", (unsigned long)received, (unsigned long)lastPut);
    }
    return nullptr;
  }

  const char *get(const Request &r, uint32_t &crc) {
    if (r.offset == returned) {
      if (!returned && (!file.open(path, O_RDONLY) || file.fileSize() != size)) return "SD_REOPEN";
      if (file.read(batch, r.length) != int(r.length)) return "SD_READ";
      lastGet = crc32Block(batch, r.length);
      crc = crc32Block(batch, r.length, crc);
      returned += r.length;
    } else if (r.offset + r.length != returned) {
      return "OFFSET";
    }
    // Последний блок остаётся в памяти до следующего GET2.
    Serial.printf("DATA %lu %lu %08lX\n", (unsigned long)r.offset,
                  (unsigned long)r.length, (unsigned long)lastGet);
    // При короткой выдаче Mac повторит запрос того же смещения.
    if (Serial.write(batch, r.length) != r.length && !Serial) return "USB_CLOSED";
    return nullptr;
  }

public:
  Transfer(FsFile &f, uint32_t bytes) : file(f), size(bytes) {}

  const char *run(uint32_t &crc) {
    // Один непрерывный участок. Учитываем время выделения в скорости записи.
    uint32_t allocationStart = micros();
    if (!file.preAllocate(size)) return "SD_PREALLOC";
    Serial.printf("READY %lu\n", (unsigned long)(micros() - allocationStart));
    while (Serial) {
      uint32_t start = millis();
      while (cursor == queued && !Serial.available()) {
        if (!Serial) return "USB_CLOSED";
        if (millis() - start >= 15000) return "IDLE";
      }
      Request r;
      if (receive(&r, sizeof(r)) != sizeof(r)) {
        rejectHeader();
        continue;
      }
      if (r.is("ABRT") && !r.offset && !r.length && !r.crc) return "ABORTED";
      if (r.is("END2") && returned == size && r.offset == size && !r.length && !r.crc)
        return file.close() ? nullptr : "SD_CLOSE";
      const char *error;
      if (r.is("PUT4") && !returned && r.offset < size && r.offset % sizeof(batch) == 0) {
        error = put(r);
      } else if (r.is("GET2") && received == size && !r.crc && r.offset < size &&
                 r.offset % blockBytes == 0 && r.length == min(blockBytes, size - r.offset)) {
        error = get(r, crc);
      } else {
        rejectHeader();
        continue;
      }
      if (error) return error;
    }
    return "USB_CLOSED";
  }
};
