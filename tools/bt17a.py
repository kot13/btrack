#!/usr/bin/env python3
"""BT17A. Проверка USB Serial и microSD на Mac без сторонних пакетов."""
import argparse
import errno
import fcntl
import glob
import hashlib
import os
from pathlib import Path
import re
import select
import struct
import subprocess
import sys
import termios
import time
import zlib
from contextlib import contextmanager, nullcontext

MIB = 1024 * 1024
WINDOW = 256 * 1024
BLOCK = 32 * 1024
USB_BLOCK = 64 * 1024
REQUEST = struct.Struct('<4sIII')


class DeviceError(ValueError):
    """Фатальная ошибка с завершением сеанса на плате."""

    def __init__(self, code):
        self.code = code
        super().__init__(f"BT17A сообщает {code}")


class Port:
    def __init__(self, fd):
        self.fd = fd
        self.buffer = bytearray()

    def send(self, data):
        data = memoryview(data)
        while data:
            if not select.select([], [self.fd], [], 15)[1]:
                raise TimeoutError("тайм-аут отправки")
            try:
                n = os.write(self.fd, data)
            except BlockingIOError:
                continue
            if not n:
                raise OSError("порт закрыт при записи")
            data = data[n:]

    def receive(self, deadline):
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0 or not select.select([self.fd], [], [], remaining)[0]:
                raise TimeoutError("нет ответа от BT17A")
            try:
                data = os.read(self.fd, 65536)
            except BlockingIOError:
                continue
            if not data:
                raise OSError("порт закрыт при чтении")
            self.buffer.extend(data)
            return

    def line(self, timeout=15, limit=128, encoding="ascii"):
        deadline = time.monotonic() + timeout
        while b"\n" not in self.buffer and len(self.buffer) < limit:
            self.receive(deadline)
        end = self.buffer.find(b"\n")
        if not 0 <= end < limit:
            raise ValueError("неверный заголовок USB")
        try:
            line = self.buffer[:end].decode(encoding)
        except UnicodeDecodeError as error:
            raise ValueError("двоичные данные вместо заголовка") from error
        del self.buffer[:end + 1]
        if line.startswith("ERR "):
            raise DeviceError(line[4:])
        return line

    def discard_reply(self):
        # После сбоя GET2 часть блока ещё может идти по USB. Однократная
        # очистка очереди оставляла эти байты перед следующим заголовком.
        self.buffer.clear()
        limit = time.monotonic() + 2
        while time.monotonic() < limit:
            try:
                self.receive(min(limit, time.monotonic() + 0.2))
            except TimeoutError:
                return
            self.buffer.clear()
        raise TimeoutError("поток не остановился после ошибки блока")

    def expect(self, expected):
        actual = self.line()
        if actual != expected:
            raise ValueError(f"ожидалось {expected!r}, получено {actual!r}")

    def read_block(self, size):
        self.expect(f"DATA {size}")
        return self.payload(size)

    def payload(self, size, timeout=15):
        deadline = time.monotonic() + timeout
        while len(self.buffer) < size:
            self.receive(deadline)
        result = self.buffer[:size]
        del self.buffer[:size]
        return result


def check_port(path):
    # TIOCEXCL запрещает новые открытия, но не отключает уже запущенный монитор.
    paths = [path]
    if path.startswith(("/dev/cu.", "/dev/tty.")):
        paths.append(("/dev/tty." if path.startswith("/dev/cu.") else "/dev/cu.") +
                     path.split(".", 1)[1])
    try:
        result = subprocess.run(["/usr/sbin/lsof", "-nP", "-t", "--", *paths],
                                capture_output=True, text=True, timeout=3)
    except (OSError, subprocess.TimeoutExpired):
        return  # Остаётся системная проверка при открытии.
    for pid in result.stdout.splitlines():
        if pid.isdigit() and int(pid) != os.getpid():
            raise OSError(errno.EBUSY, f"порт занят процессом {pid}", path)


@contextmanager
def connect(path):
    try:
        check_port(path)
        fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    except OSError as error:
        if error.errno == errno.EBUSY:
            raise ValueError(f"{path} занят. Закройте вкладку Serial Monitor в Arduino IDE "
                             "и другие программы, использующие порт. Повторите запуск.") from error
        raise
    try:
        fcntl.ioctl(fd, termios.TIOCEXCL)
        attrs = termios.tcgetattr(fd)
        # Никакого эха, преобразования строк или XON/XOFF в двоичном потоке.
        attrs[0] = attrs[1] = attrs[3] = 0
        attrs[2] = termios.CLOCAL | termios.CREAD | termios.CS8 | termios.HUPCL
        attrs[4] = attrs[5] = termios.B115200
        attrs[6][termios.VMIN] = 1
        attrs[6][termios.VTIME] = 0
        termios.tcsetattr(fd, termios.TCSAFLUSH, attrs)
        yield Port(fd)
    finally:
        os.close(fd)


def chunks(source, size):
    if source:
        source.seek(0)
    for offset in range(0, size, WINDOW):
        length = min(WINDOW, size - offset)
        if source:
            data = source.read(length)
            if len(data) != length:
                raise ValueError("исходный файл укоротился")
        else:
            # Воспроизводимые разные окна, без большого файла на Mac.
            data = hashlib.shake_256(b"BT17A" + offset.to_bytes(4, "little")).digest(length)
        yield data


def speed(label, size, start):
    seconds = time.monotonic() - start
    print(f"{label} — {size / 1e6 / seconds:.2f} МБ/с за {seconds:.3f} с", flush=True)


def progress(label, count, size):
    if sys.stderr.isatty() and (count % (8 * MIB) == 0 or count == size):
        print(f"\r{label} {count * 100 // size:3d}%", file=sys.stderr,
              end="\n" if count == size else "", flush=True)


def transfer(port, source, size, paced=False):
    # До опознания скетча вообще ничего не посылаем в порт.
    hello = port.line(5)
    preallocated = hello in ("BT17A.1/5", "BT17A.1/6", "BT17A.1/7")
    if not preallocated and hello not in ("BT17A/1", "BT17A.1/4"):
        raise ValueError("порт не подтвердил BT17A, передача отменена")
    print(f"{hello} подключён · проверка свободного места на microSD", flush=True)
    port.send(f"SEND {size}\n".encode())
    reply = port.line(120)  # подсчёт свободных кластеров на большой карте
    if reply == hello:  # повтор приветствия на границе секунды
        reply = port.line(120)
    allocation_us = 0
    if preallocated:
        if not re.fullmatch(r"READY [0-9]+", reply):
            raise ValueError(f"вместо READY со временем выделения получено {reply!r}")
        allocation_us = int(reply.split()[1])
        print(f"Выделение места на SD — {allocation_us} мкс (включено в запись)", flush=True)
    elif reply != "READY":
        raise ValueError(f"вместо READY получено {reply!r}")

    burst = 4096 if paced else WINDOW + 32
    if paced:
        print("Режим --paced · по 4 КиБ с паузой 1 мс внутри каждой порции 256 КиБ", flush=True)
    if hello.startswith("BT17A.1/"):
        expected_crc, actual_crc, received, mismatch, read_start = transfer_171(
            port, source, size, burst, allocation_us)
    else:
        expected_crc, actual_crc, received, mismatch, read_start = transfer_v1(port, source, size, burst)
    if source and os.fstat(source.fileno()).st_size != size:
        raise ValueError("изменился размер исходного файла")
    done = port.line()
    speed("microSD → Mac со сверкой", received, read_start)
    if not re.fullmatch(r"DONE [0-9A-F]{8}", done):
        raise ValueError(f"нет подтверждения очистки, ответ {done!r}")
    print(f"CRC32 · отправлено {expected_crc:08X} · карта {done[5:]} · получено {actual_crc:08X}")
    if mismatch is not None:
        raise ValueError(f"первое различие по смещению {mismatch} байт")
    if done != f"DONE {expected_crc:08X}" or actual_crc != expected_crc:
        raise ValueError("не совпали CRC32")
    print(f"PASS — {received} байт совпали, /BT17A.TMP удалён")


def transfer_v1(port, source, size, burst):
    start = time.monotonic()
    confirmed = expected_crc = 0
    last_ack = start
    for data in chunks(source, size):
        queued = confirmed + len(data)
        before_send = time.monotonic()
        for offset in range(0, len(data), burst):
            if offset:
                time.sleep(0.001)
            port.send(data[offset:offset + burst])
        after_send = time.monotonic()
        expected_crc = zlib.crc32(data, expected_crc)
        try:
            if queued < size:
                port.expect(f"ACK {queued}")
            else:
                stored = port.line()
                result = re.fullmatch(rf"STORED {size} ([0-9]+) ([0-9]+)", stored)
                if not result:
                    raise ValueError(f"не подтверждена запись {size} байт, ответ {stored!r}")
        except (ValueError, OSError) as error:
            raise ValueError(
                f"{error}. Плата подтвердила {confirmed} байт, Mac передал драйверу {queued}. "
                f"До отправки {before_send - last_ack:.3f} с, "
                f"отправка порции {after_send - before_send:.3f} с, "
                f"ожидание ответа {time.monotonic() - after_send:.3f} с"
            ) from error
        last_ack = time.monotonic()
        confirmed = queued
        progress("Запись", confirmed, size)
    speed("Mac → microSD", size, start)
    print(f"Самая долгая запись блока — {result[1]} мкс, синхронизация и закрытие — {result[2]} мкс")

    start = time.monotonic()
    port.send(b"READ\n")
    received = actual_crc = 0
    mismatch = None
    for data in chunks(source, size):
        for offset in range(0, len(data), BLOCK):
            wanted = data[offset:offset + BLOCK]
            got = port.read_block(len(wanted))
            actual_crc = zlib.crc32(got, actual_crc)
            if got != wanted and mismatch is None:
                mismatch = received + next(i for i, b in enumerate(got) if b != wanted[i])
            received += len(got)
        progress("Сверка", received, size)
    return expected_crc, actual_crc, received, mismatch, start


def read_blocks(source, size):
    for chunk in chunks(source, size):
        for i in range(0, len(chunk), USB_BLOCK):
            yield chunk[i:i + USB_BLOCK]


def exchange(port, frame, burst, check, resend=None):
    op, offset, _, _ = REQUEST.unpack_from(frame)
    for attempt in range(4):
        for i in range(0, len(frame), burst):
            if i:
                time.sleep(0.001)
            port.send(frame[i:i + burst])
        try:
            # Запись предыдущей группы на карте может ещё идти после ACK.
            header = port.line(10 if op == b"PUT4" else 4)
            if header.startswith("NAK "):
                missing = re.fullmatch(rf"NAK {offset} ([1-9]|1[0-5]) (CRC|SHORT)", header)
                if resend and missing:
                    frame = resend(int(missing[1]))
                raise ValueError(header)
            return check(header), attempt
        except DeviceError:
            raise
        except (TimeoutError, ValueError) as error:
            port.discard_reply()
            if attempt == 3:
                # Сначала дать плате закрыть и убрать временный файл.
                port.send(REQUEST.pack(b"ABRT", 0, 0, 0))
                try:
                    port.line(4)
                except DeviceError as abort:
                    if abort.code != "ABORTED":
                        raise
                raise ValueError(f"{op.decode()} на смещении {offset}, исчерпаны 3 повтора — {error}") from error
            print(f"{op.decode()} · {offset} · повтор {attempt + 1}/3 · {error}", flush=True)


def transfer_171(port, source, size, burst, allocation_us):
    start = time.monotonic() - allocation_us / 1e6
    offset = expected_crc = put_retries = 0
    for data in chunks(source, size):
        blocks = [data[i:i + USB_BLOCK] for i in range(0, len(data), USB_BLOCK)]
        full = (1 << len(blocks)) - 1
        table = b"".join(struct.pack("<I", zlib.crc32(b)) for b in blocks).ljust(16, b"\0")
        checksum = zlib.crc32(table)
        end = offset + len(data)

        def encode(mask):
            if mask & ~full:
                mask = full
            prefix = struct.pack("<4sII", b"PUT4", offset, mask)
            header = prefix + struct.pack("<I", zlib.crc32(prefix + table)) + table
            return b"".join([header] + [b for i, b in enumerate(blocks) if mask & (1 << i)])

        def check_ack(header):
            if end == size:
                result = re.fullmatch(rf"STORED {size} {checksum:08X} ([0-9]+) ([0-9]+) ([0-9]+)"
                                      r"(?: ([0-9]+))?", header)
                if result:
                    return result
            elif header == f"ACK {end} {checksum:08X}":
                return None
            raise ValueError(f"неверное подтверждение {header!r}")

        result, retries = exchange(port, encode(full), burst, check_ack, encode)
        put_retries += retries
        offset = end
        expected_crc = zlib.crc32(data, expected_crc)
        progress("Запись", offset, size)
    print(f"BT17A.1 · повторы записи {put_retries}")
    speed("Mac → microSD", size, start)
    print(f"Во время записи SD принято {result[3]} байт следующей передачи")
    if result[4] is not None:
        print(f"Запись всех групп с приёмом USB — {result[4]} мкс")
    print(f"Самая долгая запись буфера — {result[1]} мкс, синхронизация и закрытие — {result[2]} мкс")

    start = time.monotonic()
    received = actual_crc = read_retries = 0
    mismatch = None
    for wanted in read_blocks(source, size):
        length = len(wanted)

        def check_data(header):
            if not header.startswith(f"DATA {received} {length} "):
                raise ValueError(f"неверный ответ {header!r}")
            got = port.payload(length, 2)
            if header != f"DATA {received} {length} {zlib.crc32(got):08X}":
                raise ValueError("не совпала CRC32 блока")
            return got

        request = REQUEST.pack(b"GET2", received, length, 0)
        got, retries = exchange(port, request, burst, check_data)
        read_retries += retries
        actual_crc = zlib.crc32(got, actual_crc)
        if got != wanted and mismatch is None:
            mismatch = received + next(i for i, b in enumerate(got) if b != wanted[i])
        received += len(got)
        progress("Сверка", received, size)
    port.send(REQUEST.pack(b"END2", size, 0, 0))
    print(f"BT17A.1 · повторы чтения {read_retries}")
    return expected_crc, actual_crc, received, mismatch, start


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--list", action="store_true", help="показать порты без подключения")
    parser.add_argument("--paced", action="store_true", help="передавать по 4 КиБ с паузами по 1 мс")
    parser.add_argument("--port", help="путь /dev/cu.usbmodem… при нескольких устройствах")
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--mib", type=int, default=256, help="объём теста в МиБ (по умолчанию 256)")
    group.add_argument("--file", type=Path, help="отправить существующий файл вместо генератора")
    args = parser.parse_args()
    ports = sorted(glob.glob("/dev/cu.usbmodem*"))
    if args.list:
        print("\n".join(ports) or "Нет портов /dev/cu.usbmodem*")
        return
    if not args.port and len(ports) != 1:
        parser.error("нужен один порт USB Serial, проверьте --list и укажите --port")
    path = args.port or ports[0]
    with (args.file.open("rb") if args.file else nullcontext()) as source:
        size = os.fstat(source.fileno()).st_size if source else args.mib * MIB
        if not 1 <= size <= 1024 * MIB:
            parser.error("размер должен быть от 1 байта до 1024 МиБ")
        print(f"BT17A · {path} · {size} байт · ожидание платы", flush=True)
        with connect(path) as port:
            transfer(port, source, size, paced=args.paced)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        print("\nТест прерван с клавиатуры", file=sys.stderr)
        sys.exit(130)
    except (OSError, termios.error, ValueError) as error:
        print(f"\nFAIL — {error}", file=sys.stderr)
        sys.exit(1)
