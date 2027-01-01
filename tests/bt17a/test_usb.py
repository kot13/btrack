"""Проверка настоящих обработчиков BT17A на виртуальном порту macOS."""
import io
import fcntl
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import termios
import unittest
from contextlib import contextmanager, redirect_stdout

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import bt17a


class BoardTest(unittest.TestCase):
    flags = []

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.device = Path(cls.tmp.name) / "device"
        folder = ROOT / "tests/bt17a"
        subprocess.run(["c++", "-std=c++17", "-O2", *cls.flags, "-I", folder, folder / "device.cpp",
                        "-o", cls.device], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    @contextmanager
    def board(self, **env):
        with tempfile.TemporaryDirectory() as sd:
            self.card_file = Path(sd) / "BT17A.TMP"
            master, slave = os.openpty()
            try:
                with bt17a.connect(os.ttyname(slave)) as port:
                    with subprocess.Popen([self.device, str(master)], cwd=sd, pass_fds=(master,),
                                          env={**os.environ, **env}) as device:
                        try:
                            yield port
                        finally:
                            device.terminate()
            finally:
                os.close(master)
                os.close(slave)


class USBTest(BoardTest):
    def test_generated(self):
        with self.board() as port, redirect_stdout(io.StringIO()) as out:
            bt17a.transfer(port, None, 2 * bt17a.MIB)
            self.assertIn("PASS", out.getvalue())
            self.assertFalse(self.card_file.exists())

    def test_binary_tail(self):
        with self.board() as port, tempfile.TemporaryFile() as f, redirect_stdout(io.StringIO()) as out:
            size = f.write(bytes(range(256)) * 1024 + b"\x00\n\xff")
            bt17a.transfer(port, f, size)
            self.assertIn("PASS", out.getvalue())

    def test_paced_upload(self):
        with self.board() as port, redirect_stdout(io.StringIO()) as out:
            send = port.send
            lengths = []

            def record(data):
                lengths.append(len(data))
                send(data)

            port.send = record
            bt17a.transfer(port, None, bt17a.WINDOW + 13, paced=True)
            self.assertEqual(lengths[1:-1], [4096] * 64 + [13])
            self.assertIn("PASS", out.getvalue())

    def test_echo_before_send(self):
        with self.board() as port:
            port.expect("BT17A/1")
            port.send(b"BT17A/1\r\nSEND 1\n")
            port.expect("READY")
            port.send(b"x")
            self.assertTrue(port.line().startswith("STORED 1 "))
            port.send(b"CANCEL\n")
            with self.assertRaisesRegex(ValueError, "EXPECT_READ"):
                port.line()
            self.assertFalse(self.card_file.exists())

    def test_size_limits(self):
        for size in (0, 1024 ** 3 + 1, 2 ** 32 + 1):
            with self.subTest(size=size), self.board() as port:
                port.expect("BT17A/1")
                port.send(f"SEND {size}\n".encode())
                with self.assertRaisesRegex(ValueError, "BAD_SIZE"):
                    port.line()
                self.assertFalse(self.card_file.exists())

    def test_corruption(self):
        with self.board() as port, redirect_stdout(io.StringIO()):
            send = port.send

            def damage(data):
                if data == b"READ\n":
                    with self.card_file.open("r+b") as f:
                        f.seek(70000)
                        old = f.read(1)[0]
                        f.seek(70000)
                        f.write(bytes([old ^ 1]))
                send(data)

            port.send = damage
            with self.assertRaisesRegex(ValueError, "70000"):
                bt17a.transfer(port, None, bt17a.MIB)
            self.assertFalse(self.card_file.exists())

    def test_missing_byte_after_ack(self):
        # Эмулируем потерю байта по пути от драйвера к приёмнику.
        for size in (2 * bt17a.WINDOW, 3 * bt17a.WINDOW):
            with self.subTest(size=size), self.board(FAST_TIMEOUT="1") as port:
                send = port.send
                windows = 0

                def drop_one(data):
                    nonlocal windows
                    if len(data) == bt17a.WINDOW:
                        windows += 1
                    send(data[:-1] if windows == 2 else data)

                port.send = drop_one
                with self.assertRaisesRegex(ValueError, "RX_TIMEOUT.*262144.*524288"):
                    bt17a.transfer(port, None, size)
                self.assertFalse(self.card_file.exists())

    def test_existing(self):
        with self.board() as port:
            self.card_file.write_bytes(b"keep")
            with self.assertRaisesRegex(ValueError, "FILE_EXISTS"):
                bt17a.transfer(port, None, 1)
            self.assertEqual(self.card_file.read_bytes(), b"keep")

    def test_errors(self):
        for env, code in [({"FULL": "1"}, "NO_SPACE"), ({"SHORT_WRITE": "1"}, "SD_WRITE")]:
            with self.subTest(code=code), self.board(**env) as port:
                with self.assertRaisesRegex(ValueError, code):
                    bt17a.transfer(port, None, 37)
                self.assertFalse(self.card_file.exists())

    def test_wrong_device(self):
        port = bt17a.Port(-1)
        port.buffer.extend(b"BT15B READY\n")
        with self.assertRaisesRegex(ValueError, "отменена"):
            bt17a.transfer(port, None, 1)

    def test_monitor_owns_port(self):
        master, slave = os.openpty()
        try:
            for exclusive in (False, True):
                with self.subTest(exclusive=exclusive):
                    if exclusive:
                        fcntl.ioctl(slave, termios.TIOCEXCL)
                    result = subprocess.run(
                        [sys.executable, ROOT / "tools/bt17a.py", "--port", os.ttyname(slave), "--mib", "1"],
                        capture_output=True, text=True, timeout=8)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn("Serial Monitor", result.stderr)
        finally:
            os.close(slave)
            os.close(master)


class USB171Test(BoardTest):
    flags = ["-DBT17A1"]

    def test_protocol_7(self):
        # Один и тот же пример для утилиты, скетча и будущего клиента Studio.
        vector = json.loads(Path(__file__).with_name("protocol-7.json").read_text())
        group = b"".join(bytes([i]) * 65536 for i in range(4))
        tail = b"123456789"
        with self.board() as port, redirect_stdout(io.StringIO()) as out:
            send, line = port.send, port.line
            frames, replies = [], []

            def transmit(frame):
                frames.append(frame)
                if frame.startswith(b"PUT4") and len(frames) == 2:
                    frame = bytearray(frame)
                    frame[32 + 65536] ^= 1
                send(frame)

            def receive(*args):
                reply = line(*args)
                replies.append(reply)
                return reply

            port.send, port.line = transmit, receive
            with tempfile.TemporaryFile() as source:
                size = source.write(group + tail)
                bt17a.transfer(port, source, size)
            self.assertEqual(frames[0], (vector["send"] + "\n").encode())
            self.assertEqual(frames[1], bytes.fromhex(vector["put4_hex"]) + group)
            self.assertEqual(frames[2], bytes.fromhex(vector["retry_hex"]) + group[65536:131072])
            self.assertEqual(frames[3], bytes.fromhex(vector["tail_hex"]) + tail)
            self.assertEqual(frames[-2].hex(), vector["get2_tail_hex"])
            self.assertEqual(frames[-1].hex(), vector["end2_hex"])
            self.assertEqual(replies[0], vector["hello"])
            self.assertRegex(replies[1], r"^READY [0-9]+$")
            self.assertEqual(replies[2:4], [vector["nak"], vector["ack"]])
            self.assertRegex(replies[4], "^" + vector["stored_prefix"] + r"[0-9]+( [0-9]+){3}$")
            self.assertEqual(replies[-2:], [vector["data_tail"], vector["done"]])
            self.assertIn("PASS", out.getvalue())

    def test_preallocation_error(self):
        with self.board(NO_EXTENT="1") as port, redirect_stdout(io.StringIO()):
            with self.assertRaisesRegex(bt17a.DeviceError, "SD_PREALLOC"):
                bt17a.transfer(port, None, bt17a.MIB)
            self.assertFalse(self.card_file.exists())

    def test_write_timing(self):
        with self.board(SLOW_SD="1") as port, redirect_stdout(io.StringIO()) as out:
            bt17a.transfer(port, None, 2 * bt17a.WINDOW)
            self.assertIn("Выделение места на SD", out.getvalue())
            self.assertRegex(out.getvalue(), r"Запись всех групп с приёмом USB — [1-9][0-9]* мкс")
            self.assertIn("PASS", out.getvalue())

    def test_slow_confirmation(self):
        # На стенде самая долгая группа заняла 4,24 с.
        with self.board(SD_STALL="1") as port, redirect_stdout(io.StringIO()) as out:
            bt17a.transfer(port, None, bt17a.WINDOW)
            self.assertIn("повторы записи 0", out.getvalue())
            self.assertIn("PASS", out.getvalue())

    def test_prefetch_does_not_wait_for_missing_bytes(self):
        # Вторая группа короткая. Даже если счётчик готовых байт завышен,
        # запись первой должна закончиться без ожидания следующей команды.
        with self.board(STALE_COUNT="1", FAST_TIMEOUT="1") as port:
            with redirect_stdout(io.StringIO()) as out:
                bt17a.transfer(port, None, bt17a.WINDOW + 17)
            self.assertIn("повторы записи 0", out.getvalue())
            self.assertIn("PASS", out.getvalue())

    def test_file_tails(self):
        for size in (1, 2, 3, 4, 65535, 65536, 65537, 262143):
            with self.subTest(size=size), self.board() as port, tempfile.TemporaryFile() as f:
                f.write((bytes(range(256)) * 1024)[:size])
                with redirect_stdout(io.StringIO()) as out:
                    bt17a.transfer(port, f, size)
                    self.assertIn(f"PASS — {size} байт", out.getvalue())

    def test_existing(self):
        with self.board() as port:
            self.card_file.write_bytes(b"keep")
            with self.assertRaisesRegex(ValueError, "FILE_EXISTS"):
                bt17a.transfer(port, None, 1)
            self.assertEqual(self.card_file.read_bytes(), b"keep")

    def test_sd_error_after_ack(self):
        with self.board(SHORT_WRITE="1") as port, redirect_stdout(io.StringIO()) as out:
            with self.assertRaisesRegex(bt17a.DeviceError, "SD_WRITE"):
                bt17a.transfer(port, None, bt17a.WINDOW + 9)
            self.assertNotIn("PASS", out.getvalue())
            self.assertFalse(self.card_file.exists())

    def test_return_header_with_trailing_data(self):
        with self.board() as port, redirect_stdout(io.StringIO()) as out:
            line = port.line
            damaged = False

            def damage(*args):
                nonlocal damaged
                header = line(*args)
                if header.startswith("DATA ") and not damaged:
                    damaged = True
                    raise TimeoutError("неполный заголовок")
                return header

            port.line = damage
            bt17a.transfer(port, None, bt17a.MIB)
            self.assertIn("повторы чтения 1", out.getvalue())
            self.assertIn("PASS", out.getvalue())

    def test_receive_during_sd_write(self):
        with self.board(SLOW_SD="1") as port, redirect_stdout(io.StringIO()) as out:
            bt17a.transfer(port, None, bt17a.MIB)
            # Пока SD занята, Mac успевает передать три следующих запроса.
            counts = [int(line.split()[-4]) for line in out.getvalue().splitlines()
                      if line.startswith("Во время записи SD принято ")]
            self.assertGreater(counts[0], 3 * 192 * 1024)
            self.assertLessEqual(counts[0], 3 * (bt17a.WINDOW + 32))
            self.assertIn("PASS", out.getvalue())

    def test_selective_repeat(self):
        with self.board() as port, redirect_stdout(io.StringIO()) as out:
            send = port.send
            lengths = []

            def corrupt_second(frame):
                if frame.startswith(b"PUT4"):
                    lengths.append(len(frame))
                    if len(lengths) == 1:
                        frame = bytearray(frame)
                        frame[32 + 65536] ^= 1
                send(frame)

            port.send = corrupt_second
            bt17a.transfer(port, None, 4 * 65536)
            self.assertEqual(lengths, [32 + 4 * 65536, 32 + 65536])
            self.assertIn("PASS", out.getvalue())

    def test_retry_limit(self):
        with self.board() as port, redirect_stdout(io.StringIO()) as out:
            send = port.send
            aborts = []

            def damage(frame):
                if frame.startswith(b"PUT4"):
                    frame = frame[:-1] + bytes([frame[-1] ^ 1])
                if frame.startswith(b"ABRT"):
                    aborts.append(frame.hex())
                send(frame)
            port.send = damage
            with self.assertRaisesRegex(ValueError, "3 повтора"):
                bt17a.transfer(port, None, 1)
            vector = json.loads(Path(__file__).with_name("protocol-7.json").read_text())
            self.assertEqual(aborts, [vector["abrt_hex"]])
            self.assertNotIn("PASS", out.getvalue())
            self.assertFalse(self.card_file.exists())

    def test_return_crc(self):
        with self.board() as port, redirect_stdout(io.StringIO()) as out:
            payload = port.payload
            damaged = False

            def damage(*args):
                nonlocal damaged
                data = payload(*args)
                if not damaged:
                    damaged = True
                    data[-1] ^= 1
                return data

            port.payload = damage
            bt17a.transfer(port, None, bt17a.MIB)
            self.assertIn("повторы чтения 1", out.getvalue())
            self.assertIn("PASS", out.getvalue())

    def test_lost_ack(self):
        with self.board() as port, redirect_stdout(io.StringIO()) as out:
            line = port.line
            missing = ["ACK 262144 ", "ACK 524288 ", "STORED "]

            def drop_ack(*args):
                header = line(*args)
                if missing and header.startswith(missing[0]):
                    missing.pop(0)
                    raise TimeoutError("потеря подтверждения")
                return header

            port.line = drop_ack
            bt17a.transfer(port, None, 2 * bt17a.WINDOW + 17)
            self.assertFalse(missing)
            self.assertIn("повторы записи 3", out.getvalue())
            self.assertIn("PASS", out.getvalue())
            self.assertFalse(self.card_file.exists())

    def test_bad_upload(self):
        for fault in ("crc", "short", "header"):
            with self.subTest(fault=fault), self.board(FAST_TIMEOUT="1") as port:
                send = port.send
                damaged = False

                def damage(frame):
                    nonlocal damaged
                    if frame.startswith(b"PUT4") and not damaged:
                        damaged = True
                        if fault == "header":
                            frame = frame[1:]
                        else:
                            frame = frame[:-1] + (b"" if fault == "short" else bytes([frame[-1] ^ 1]))
                    send(frame)

                port.send = damage
                with redirect_stdout(io.StringIO()) as out:
                    bt17a.transfer(port, None, bt17a.MIB)
                self.assertIn("PASS", out.getvalue())
                self.assertIn("2C77E7F5", out.getvalue())
                self.assertIn("повторы записи 1", out.getvalue())
                self.assertFalse(self.card_file.exists())


if __name__ == "__main__":
    unittest.main()
