"""BT17B, настоящие скетч и клиент, PTY и временная карта на Mac."""
from contextlib import contextmanager, redirect_stdout
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import wave

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools'))
import bt17a
import bt17b


def song(tree, number, frames=17):
    folder = tree / "library" / number
    folder.mkdir(parents=True)
    with wave.open(str(folder / "audio.wav"), "wb") as w:
        w.setparams((2, 2, 44100, 0, "NONE", "NONE"))
        w.writeframes(bytes([int(number) % 256]) * frames * 4)
    meta = dict(id=number, title="Песня " + number, artist="", channels=["L", "R"],
                routes=[65, 130], repeat=False)
    (folder / "track.json").write_text(json.dumps(meta, ensure_ascii=False))


class Upload(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.device = Path(cls.tmp.name) / "device"
        subprocess.run(["c++", "-std=c++17", "-O2", "-I", ROOT / "tests/bt17a",
                        ROOT / "tests/bt17b/device.cpp", "-o", cls.device], check=True)
        cls.player = Path(cls.tmp.name) / "catalog"
        subprocess.run(["c++", "-std=c++17", "-O2", ROOT / "tests/bt17b/catalog.cpp",
                        "-o", cls.player], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.card = self.root / "BTRACK"
        self.src = self.root / "mac/BTRACK"
        for tree in (self.card, self.src):
            (tree / "playlists").mkdir(parents=True)
            (tree / "settings.json").write_text('{"start":"0001"}')
            song(tree, "0001", 70000 if tree == self.src else 12)
        (self.card / "library/0001/mix0.bin").write_bytes(b"keep")
        (self.card / "playlists/live.json").write_text('{"title":"old","tracks":["0001"]}')
        self.old = {p: p.read_bytes() for p in self.card.rglob("*") if p.is_file()}

    def tearDown(self):
        for p, data in self.old.items():
            self.assertEqual(p.read_bytes(), data, p)

    @contextmanager
    def board(self, **env):
        master, slave = os.openpty()
        try:
            with bt17a.connect(os.ttyname(slave)) as port:
                with subprocess.Popen([self.device, str(master)], cwd=self.root,
                                      pass_fds=(master,), env={**os.environ, **env}) as dev:
                    try:
                        yield port
                    finally:
                        dev.terminate()
        finally:
            os.close(slave)
            os.close(master)

    def upload(self, **env):
        plan = bt17b.prepare(self.src)
        with self.board(**env) as port, redirect_stdout(io.StringIO()) as out:
            bt17b.upload(port, plan)
        return out.getvalue()

    def test_song(self):
        self.assertIn("SAVED T 0002", self.upload())
        target = self.card / "library/0002"
        self.assertEqual((self.src / "library/0001/audio.wav").read_bytes(),
                         (target / "audio.wav").read_bytes())
        self.assertEqual(json.loads((target / "track.json").read_text())["id"], "0002")
        self.assertEqual(len(list(self.card.glob("playlists/*.json"))), 1)

    def make_set(self):
        song(self.src, "0002")
        (self.src / "playlists/live.json").write_text(json.dumps({
            "title": "Сет", "auto": True, "tracks": ["0001", "0002", "0001"]}))

    def test_protocol_1(self):
        self.make_set()
        vector = json.loads(Path(__file__).with_name("protocol-1.json").read_text())
        lines, replies, payloads = [], [], []
        with self.board() as port, redirect_stdout(io.StringIO()):
            send, line = port.send, port.line

            def transmit(frame):
                if frame.startswith(b"PUT4") and frame[32:33] == b"{":
                    payloads.append(json.loads(frame[32:]))
                elif not frame.startswith((b"PUT4", b"GET2", b"END2")):
                    lines.append(frame.decode().rstrip("\n"))
                send(frame)

            def receive(*args):
                reply = line(*args)
                replies.append(reply)
                return reply

            port.send, port.line = transmit, receive
            bt17b.upload(port, bt17b.prepare(self.src))
        items = vector["items"]
        self.assertEqual(replies[0], vector["hello"])
        self.assertEqual(int(replies[1].split()[2]), vector["cluster_bytes"])
        self.assertEqual(lines[:4], ["OPEN"] + [x["plan"] for x in items])
        self.assertEqual(replies[2:5], [x["new"] for x in items])
        self.assertEqual(lines[4], f"BEGIN {replies[1].split()[5]} {vector['required_clusters']}")
        self.assertEqual([x for x in lines if x.startswith("PUT ")], [x["put"] for x in items])
        self.assertEqual([x for x in replies if x.startswith("SAVED ")], [x["saved"] for x in items])
        self.assertEqual(payloads, [x["json"] for x in items])
        self.assertEqual((lines[-1], replies[-1]), ("END", "DONE"))

    def test_set_repeated(self):
        self.make_set()
        (self.card / "playlists/usb0001.json").write_bytes(b"keep")
        self.assertIn("SAVED P 0002", self.upload())
        self.assertEqual(json.loads((self.card / "playlists/usb0002.json").read_text()),
                         dict(title="Сет", auto=True, tracks=["0002", "0003", "0002"]))
        self.assertIn("новых объектов 0", self.upload())
        self.assertEqual(len(list((self.card / "library").iterdir())), 3)
        self.assertEqual((self.card / "playlists/usb0001.json").read_bytes(), b"keep")

    def test_bt15b_set_with_click(self):
        self.make_set()
        folder = self.src / "library/0001"
        with wave.open(str(folder / "audio.wav"), "wb") as w:
            w.setparams((9, 2, 44100, 0, "NONE", "NONE"))
            w.writeframes(bytes(18 * 44100))
        meta = dict(id="0001", title="Клик", artist="", channels=["стем"] * 8 + ["Click"],
                    routes=[64, 128, 65, 130, 68, 136, 80, 160, 192], repeat=False)
        (folder / "track.json").write_text(json.dumps(meta, ensure_ascii=False))
        self.upload()
        catalog = subprocess.check_output([self.player], cwd=self.root, text=True)
        self.assertIn("LIB tracks=3 playlists=2 skipped=0", catalog)
        self.assertIn("0002 9 CH last=192", catalog)
        self.assertIn("Сет auto=1 0002 0003 0002", catalog)

    def test_moved_track_in_new_export(self):
        self.upload()
        folder = self.src / "library/0001"
        folder.rename(folder.with_name("0004"))
        path = self.src / "library/0004/track.json"
        meta = json.loads(path.read_text())
        meta["id"] = "0004"
        path.write_text(json.dumps(meta, ensure_ascii=False))
        self.assertIn("новых объектов 0", self.upload())

    def test_wrong_version_no_commands(self):
        port = bt17a.Port(-1)
        port.buffer.extend(b"BT17A.1/7\n")
        with self.assertRaisesRegex(ValueError, "BT17B/1"):
            bt17b.upload(port, bt17b.prepare(self.src))

    def test_receipt_recovery(self):
        with self.assertRaisesRegex(ValueError, "RECOVERY"):
            self.upload(FAIL_RECEIPT="1")
        self.assertTrue((self.card / "library/0002/audio.wav").exists())
        self.assertIn("новых объектов 0", self.upload())
        self.assertFalse((self.root / "BT17B/PENDING.BIN").exists())
        self.assertFalse((self.card / "library/0003").exists())

    def test_interrupted_set(self):
        self.make_set()
        with self.board() as port, redirect_stdout(io.StringIO()):
            send = port.send
            def drop(data):
                if data.startswith(b"PUT ") and b" T 0003 " in data:
                    raise OSError("обрыв")
                send(data)
            port.send = drop
            with self.assertRaisesRegex(OSError, "обрыв"):
                bt17b.upload(port, bt17b.prepare(self.src))
        self.assertTrue((self.card / "library/0002/track.json").exists())
        self.assertFalse((self.card / "playlists/usb0001.json").exists())
        self.assertIn("новых объектов 2", self.upload())
        self.assertEqual(len(list((self.card / "library").iterdir())), 3)

    def interrupt_song(self):
        with self.board() as port, redirect_stdout(io.StringIO()):
            send = port.send
            def stop(data):
                if data == b"META\n":
                    raise OSError("обрыв")
                send(data)
            port.send = stop
            with self.assertRaisesRegex(OSError, "обрыв"):
                bt17b.upload(port, bt17b.prepare(self.src))
        self.assertFalse((self.card / "library/0002").exists())
        self.assertTrue((self.root / "BT17B/PENDING.BIN").exists())

    def test_interrupted_song(self):
        self.interrupt_song()
        self.assertIn("SAVED T 0002", self.upload())
        self.assertFalse(list((self.root / "BT17B").glob("*.tmp")))

    def test_ambiguous_staging_is_preserved(self):
        self.interrupt_song()
        folder = next((self.root / "BT17B").glob("*.tmp"))
        (folder / "other.bin").write_bytes(b"keep")
        with self.assertRaisesRegex(ValueError, "RECOVERY"):
            self.upload()
        self.assertTrue((folder / "audio.wav").exists())
        self.assertEqual((folder / "other.bin").read_bytes(), b"keep")

    def test_corrupt_receipt_and_conflict(self):
        self.upload()
        (self.card / "library/0002/audio.wav").write_bytes(b"changed")
        with self.assertRaisesRegex(ValueError, "STALE"):
            self.upload()
        self.assertEqual((self.card / "library/0002/audio.wav").read_bytes(), b"changed")
        self.assertFalse((self.card / "library/0003").exists())

    def test_invalid_export(self):
        (self.src / "playlists/live.json").write_text('{"title":"x","tracks":["../a"]}')
        with self.assertRaises(ValueError):
            bt17b.prepare(self.src)
        (self.src / "playlists/live.json").write_text('{"title":"x","tracks":["0033"]}')
        with self.assertRaises(ValueError):
            bt17b.prepare(self.src)

    def test_card_errors(self):
        for flag, error in (("FULL", "Недостаточно"), ("NO_EXTENT", "SD_PREALLOC"),
                            ("SHORT_WRITE", "SD_JOURNAL")):
            with self.subTest(error=error), self.assertRaisesRegex(ValueError, error):
                self.upload(**{flag: "1"})
            self.assertFalse((self.card / "library/0002").exists())
            self.assertFalse((self.root / "BT17B/PENDING.BIN").exists())

    def test_limit_before_first_song(self):
        self.make_set()
        for i in range(23):
            (self.card / f"playlists/list{i}.json").write_text('{"title":"x","tracks":["0001"]}')
        with self.assertRaisesRegex(ValueError, "CATALOG_FULL"):
            self.upload()
        self.assertFalse((self.card / "library/0002").exists())
        self.assertFalse((self.root / "BT17B").exists())

    def test_catalog_changed(self):
        with self.board() as port, redirect_stdout(io.StringIO()):
            send = port.send
            def change(data):
                if data.startswith(b"BEGIN "):
                    song(self.card, "0002")
                send(data)
            port.send = change
            with self.assertRaisesRegex(ValueError, "CHANGED"):
                bt17b.upload(port, bt17b.prepare(self.src))
        self.assertFalse((self.root / "BT17B").exists())

    def test_explicit_commit_required(self):
        with self.board() as port, redirect_stdout(io.StringIO()):
            send = port.send
            def cancel(data):
                send(b"CANCEL\n" if data.startswith(b"COMMIT ") else data)
            port.send = cancel
            with self.assertRaisesRegex(ValueError, "EXPECT_COMMIT"):
                bt17b.upload(port, bt17b.prepare(self.src))
        self.assertFalse((self.card / "library/0002").exists())
        self.assertFalse((self.root / "BT17B/PENDING.BIN").exists())

    def test_wrong_crc(self):
        items = bt17b.prepare(self.src)
        items[0].crc ^= 1
        with self.board() as port, redirect_stdout(io.StringIO()):
            with self.assertRaisesRegex(ValueError, "FILE_CRC"):
                bt17b.upload(port, items)
        self.assertFalse((self.card / "library/0002").exists())

    def test_unrelated_temp(self):
        directory = self.root / "BT17B"
        directory.mkdir()
        temp = directory / (bt17b.prepare(self.src)[0].key + ".tmp")
        temp.write_bytes(b"not ours")
        with self.assertRaisesRegex(ValueError, "CONFLICT"):
            self.upload()
        self.assertEqual(temp.read_bytes(), b"not ours")
        (directory / "PENDING.BIN").write_bytes(b"not ours")
        with self.assertRaisesRegex(ValueError, "RECOVERY"):
            self.upload()
        self.assertEqual((directory / "PENDING.BIN").read_bytes(), b"not ours")

    def test_bad_metadata_on_device(self):
        items = bt17b.prepare(self.src)
        items[0].meta["routes"] = [999]
        with self.board() as port, redirect_stdout(io.StringIO()):
            with self.assertRaisesRegex(ValueError, "FORMAT"):
                bt17b.upload(port, items)
        self.assertFalse((self.card / "library/0002").exists())

    def test_block_retry(self):
        with self.board() as port, redirect_stdout(io.StringIO()):
            send = port.send
            lengths = []
            def damage(data):
                if data.startswith(b"PUT4"):
                    lengths.append(len(data))
                    if len(lengths) == 1:
                        data = bytearray(data)
                        data[65536 + 32] ^= 1
                send(data)
            port.send = damage
            bt17b.upload(port, bt17b.prepare(self.src))
            self.assertEqual(lengths[:2], [262144 + 32, 65536 + 32])
        self.assertEqual((self.card / "library/0002/audio.wav").read_bytes(),
                         (self.src / "library/0001/audio.wav").read_bytes())


if __name__ == "__main__":
    unittest.main()
