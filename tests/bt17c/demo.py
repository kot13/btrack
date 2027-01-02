"""Локальный экспорт для проверки перехода USB → PLAYER. На карту не пишет."""
import json
import math
from pathlib import Path
import struct
import sys
import wave

RATE = 44100


def metadata(path, value):
    path.write_text(json.dumps(value, ensure_ascii=False), encoding="utf-8")


def track(tree, number, title, channels, duration):
    folder = tree / "library" / number
    folder.mkdir(parents=True)
    names = [f"CH {n+1}" for n in range(channels)]
    if channels == 9:
        names[-1] = "Click"
    metadata(folder / "track.json", dict(id=number, title=title, artist="BTrack Lab",
             channels=names, routes=[65, 130, 68, 136, 80, 160, 64, 128, 192][:channels], repeat=False))
    with wave.open(str(folder / "audio.wav"), "wb") as wav:
        wav.setparams((channels, 2, RATE, 0, "NONE", "NONE"))
        for second in range(duration):
            samples = bytearray(channels * 2 * RATE)
            if channels == 9:
                # Только PH, два коротких диагностических импульса в секунду.
                for start in (RATE // 4, 3 * RATE // 4):
                    for i in range(1323):
                        v = int(1200 * math.exp(-i / 260) * math.sin(2 * math.pi * 1400 * i / RATE))
                        struct.pack_into("<h", samples, 2 * (channels * (start + i) + 8), v)
            else:
                # Повтор того же 8CH, что использовался при проверке BT17B.
                for i in range(22050):
                    v = int(640 * min(i / 882, 1, (22049-i) / 882)
                            * math.sin(2 * math.pi * (400 + 100 * second) * i / RATE))
                    struct.pack_into("<h", samples, 2 * (channels * i + second), v)
            wav.writeframesraw(samples)


if __name__ == "__main__":
    root = Path(sys.argv[1]) / "BTRACK"
    root.mkdir(parents=True)
    track(root, "0001", "BT17C TEST CLICK", 9, 6)
    track(root, "0002", "BT17B TEST 8CH", 8, 8)
    (root / "playlists").mkdir()
    metadata(root / "playlists/live.json", dict(title="BT17C USB TEST", auto=True,
             tracks=["0001", "0002", "0001"]))
    metadata(root / "settings.json", dict(start="0001"))
