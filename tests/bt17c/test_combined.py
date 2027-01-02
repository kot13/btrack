"""Проверка перехода плеер → BT17B/1 → плеер через виртуальный USB."""
from contextlib import redirect_stdout
import io
import json
import tempfile
from pathlib import Path
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tests/bt17b'))
import test_upload
import bt17a
import bt17b


class Combined(unittest.TestCase):
    setUp = test_upload.Upload.setUp
    tearDown = test_upload.Upload.tearDown
    board = test_upload.Upload.board
    make_set = test_upload.Upload.make_set

    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.device = Path(tmp.name) / "device"
        subprocess.run(["c++", "-std=c++17", "-O2", "-I", ROOT / "tests/bt17a",
                        ROOT / "tests/bt17c/device.cpp", "-o", cls.device], check=True)

    def test_import_rescan_restore_and_retry(self):
        self.make_set()
        items = bt17b.prepare(self.src)
        with self.board(LIST="1") as port, redirect_stdout(io.StringIO()) as out:
            for _ in range(2):
                bt17b.upload(port, items)
                self.assertEqual(bt17b.ask(port, "?"), "STATUS 3 2 0 0001 1 1 0")
            self.assertIn("новых объектов 0", out.getvalue())

    def test_list_index_changes_after_sort(self):
        self.make_set()
        playlist = self.src / "playlists/live.json"
        value = json.loads(playlist.read_text())
        value["title"] = "01 New"
        playlist.write_text(json.dumps(value))
        with self.board(LIST="1") as port, redirect_stdout(io.StringIO()):
            bt17b.upload(port, bt17b.prepare(self.src))
            self.assertEqual(bt17b.ask(port, "?"), "STATUS 3 2 0 0001 2 1 0")

    def test_rescan_after_partial_import(self):
        self.make_set()
        with self.board() as port, redirect_stdout(io.StringIO()):
            send = port.send

            def cancel(frame):
                if frame.startswith(b"PUT ") and b" T 0003 " in frame:
                    return send(b"END\n")
                send(frame)

            port.send = cancel
            with self.assertRaisesRegex(bt17a.DeviceError, "INCOMPLETE"):
                bt17b.upload(port, bt17b.prepare(self.src))
            self.assertEqual(bt17b.ask(port, "?"), "STATUS 2 1 0 0001 0 1 0")
        with self.board() as port, redirect_stdout(io.StringIO()):
            bt17b.upload(port, bt17b.prepare(self.src))
            self.assertEqual(bt17b.ask(port, "?"), "STATUS 3 2 0 0001 0 1 0")

    def test_busy_without_commands(self):
        for state in ("PLAY", "PAUSE", "DIRTY", "SWITCH", "STOPPING", "NO_SD"):
            with self.subTest(state=state), self.board(**{state: "1"}) as port:
                port.send = self.fail
                with self.assertRaisesRegex(ValueError, "Плеер занят"):
                    bt17b.handshake(port)
        self.assertFalse((self.root / "BT17B").exists())

    def test_device_rechecks_busy(self):
        with self.board(PLAY="1") as port:
            self.assertEqual(port.line(), "BT17C/1 PLAYER_BUSY")
            port.line()
            with self.assertRaisesRegex(bt17a.DeviceError, "PLAYER_BUSY"):
                bt17b.ask(port, "U")
            self.assertEqual(bt17b.ask(port, "?"), "STATUS 1 1 0 0001 0 1 1")

    def test_telemetry_and_unknown_version(self):
        port = bt17a.Port(-1)
        sent = []
        port.send = sent.append
        port.buffer.extend(b"BT17C/1 READY\nBT17C " + b"x"*240 + b"\nBT17B/1\n")
        self.assertEqual(bt17b.handshake(port), "BT17B/1")
        self.assertEqual(sent, [b"U"])
        for unknown in (b"BT17C/2 READY", b"BT15B READY", b"BT17C/1 READYx"):
            port.buffer.extend(unknown+b"\n")
            with self.assertRaises(ValueError):
                bt17b.handshake(port)
        self.assertEqual(sent, [b"U"])

    def test_reject_bad_open_and_return(self):
        with self.board() as port:
            bt17b.handshake(port)
            with self.assertRaisesRegex(bt17a.DeviceError, "EXPECT_OPEN"):
                bt17b.ask(port, "BAD")
            self.assertEqual(bt17b.ask(port, "?"), "STATUS 1 1 0 0001 0 1 0")

    def test_first_upload_to_empty_library(self):
        import shutil
        self.old = {}
        shutil.rmtree(self.card / "library/0001")
        (self.card / "playlists/live.json").unlink()
        with self.board() as port, redirect_stdout(io.StringIO()):
            bt17b.upload(port, bt17b.prepare(self.src))
            self.assertEqual(bt17b.ask(port, "?"), "STATUS 1 0 0 0001 0 1 0")


if __name__ == "__main__":
    unittest.main()
