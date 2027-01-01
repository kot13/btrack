// BT17A, Teensy 4.1, USB Serial. Отдельная диагностика, заменяет плеер.
#include <SdFat.h>

static SdFs card;
static const char path[] = "/BT17A.TMP";
static constexpr uint32_t limitBytes = 1024u * 1024 * 1024;
static constexpr uint32_t windowBytes = 256 * 1024;
static uint8_t block[32 * 1024];
static uint32_t crcTable[256];

void setup() {
  Serial.begin(115200);
  Serial.setTimeout(10000);
  for (uint32_t i = 0; i < 256; ++i) {
    uint32_t c = i;
    for (int bit = 0; bit < 8; ++bit)
      c = (c >> 1) ^ ((c & 1) ? 0xEDB88320u : 0u);
    crcTable[i] = c;
  }
}

// Только короткие ASCII-команды. Внутри потока данных разделителей нет.
static bool command(char *line, size_t capacity) {
  uint32_t start = millis();
  size_t n = 0;
  while (Serial && millis() - start < 10000) {
    int c = Serial.read();
    if (c < 0) continue;
    if (c == '\n') {
      line[n] = 0;
      return true;
    }
    if (c < 32 || c > 126 || n + 1 >= capacity) return false;
    line[n++] = char(c);
  }
  return false;
}

static uint32_t parseSize(const char *digits) {
  uint32_t size = 0;
  for (const char *p = digits; *p; ++p) {
    if (*p < '0' || *p > '9') return 0;
    uint32_t digit = *p - '0';
    if (size > (limitBytes - digit) / 10) return 0;
    size = size * 10 + digit;
  }
  return size;
}

static const char *transfer(FsFile &file, uint32_t size, uint32_t &crc) {
  uint32_t peakWriteUs = 0;
  Serial.print("READY\n");
  for (uint32_t pos = 0; pos < size;) {
    size_t n = min(sizeof(block), size_t(size - pos));
    if (!Serial || Serial.readBytes((char *)block, n) != n) return "RX_TIMEOUT";
    uint32_t start = micros();
    if (file.write(block, n) != n) return "SD_WRITE";
    uint32_t elapsed = micros() - start;
    if (elapsed > peakWriteUs) peakWriteUs = elapsed;
    pos += n;
    if (pos < size && pos % windowBytes == 0) Serial.printf("ACK %lu\n", (unsigned long)pos);
  }
  uint32_t syncStart = micros();
  if (!file.sync() || !file.close()) return "SD_SYNC";
  uint32_t syncUs = micros() - syncStart;
  Serial.printf("STORED %lu %lu %lu\n", (unsigned long)size,
                (unsigned long)peakWriteUs, (unsigned long)syncUs);

  char line[16];
  if (!command(line, sizeof(line)) || strcmp(line, "READ")) return "EXPECT_READ";
  if (!file.open(path, O_RDONLY) || file.fileSize() != size) return "SD_REOPEN";
  crc = 0xFFFFFFFFu;
  for (uint32_t pos = 0; pos < size;) {
    size_t n = min(sizeof(block), size_t(size - pos));
    if (file.read(block, n) != int(n)) return "SD_READ";
    for (size_t i = 0; i < n; ++i)
      crc = crcTable[(crc ^ block[i]) & 255] ^ (crc >> 8);
    if (!Serial) return "USB_CLOSED";
    Serial.printf("DATA %lu\n", (unsigned long)n);
    if (Serial.write(block, n) != n) return "USB_WRITE";
    pos += n;
  }
  crc ^= 0xFFFFFFFFu;
  return file.close() ? nullptr : "SD_CLOSE";
}

static const char *runTest(uint32_t size, uint32_t &crc) {
  if (!size) return "BAD_SIZE";
  if (!card.begin(SdioConfig(FIFO_SDIO))) return "SD_INIT";
  if (card.exists(path)) return "FILE_EXISTS";
  uint32_t freeClusters = card.freeClusterCount();
  if (freeClusters > card.clusterCount()) return "SD_SPACE";
  if (uint64_t(freeClusters) * card.bytesPerCluster() < size) return "NO_SPACE";

  // Удалять разрешено только файл, созданный именно этим вызовом.
  FsFile file;
  if (!file.open(path, O_WRONLY | O_CREAT | O_EXCL)) return "SD_CREATE";
  const char *error = transfer(file, size, crc);
  if (file.isOpen()) file.close();
  if (!card.remove(path)) return "SD_CLEANUP";
  return error;
}

void loop() {
  if (!Serial) return;
  Serial.print("BT17A/1\n");
  uint32_t start = millis();
  char line[24];
  // Пока Mac настраивает порт, драйвер может вернуть эхо приветствия.
  // До команды SEND посторонние строки не открывают сеанс.
  while (Serial && millis() - start < 1000) {
    if (!Serial.available()) continue;
    if (!command(line, sizeof(line)) || strncmp(line, "SEND ", 5)) continue;
    uint32_t crc = 0;
    const char *error = runTest(parseSize(line + 5), crc);
    if (error) {
      Serial.printf("ERR %s\n", error);
      // Остаток незавершённого окна не должен стать следующей командой.
      while (Serial) {
        Serial.clear();
        delay(10);
      }
    } else {
      Serial.printf("DONE %08lX\n", (unsigned long)crc);
      delay(100);
    }
    return;
  }
}
