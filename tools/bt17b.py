#!/usr/bin/env python3
"""Добавить на карту песню или плейлист из экспорта BTrack Studio через BT17B или плеер BT17C."""
import argparse
from dataclasses import dataclass
import glob
import hashlib
import io
import json
from pathlib import Path
import re
import struct
import sys
import termios
import time
import zlib

import bt17a
import btrack

LIMIT = 1 << 30


def require(condition, message):
    if not condition:
        raise ValueError(message)


def encode(value):
    raw = json.dumps(value, ensure_ascii=False, sort_keys=True, separators=(",", ":")).encode()
    require(len(raw) <= 8192, "JSON больше 8192 байт")
    return raw


def unique(pairs):
    require(len(dict(pairs)) == len(pairs), "Повтор ключа JSON")
    return dict(pairs)


def metadata(path):
    require(path.is_file() and not path.is_symlink() and path.stat().st_size <= 8192,
            f"Проверьте файл {path}")
    obj = json.loads(path.read_text(encoding="utf-8"), object_pairs_hook=unique)
    require(isinstance(obj, dict) and isinstance(obj.get("title"), str) and obj["title"],
            f"Нет названия в {path}")
    btrack.name(obj["title"])
    return obj


def number(value):
    return isinstance(value, str) and re.fullmatch(r"[0-9]{4}", value)


@dataclass
class Item:
    kind: str
    key: str
    meta: dict
    wav: Path = None
    size: int = 0
    crc: int = 0


def prepare(tree, playlist=None):
    """Проверить весь экспорт до открытия порта. Ничего не менять на Mac."""
    require(tree.is_dir() and not (tree / "library").is_symlink(), "Нужна папка экспорта BTRACK")
    lists = tree / "playlists"
    require(not lists.is_symlink(), "Ссылка вместо playlists")
    choices = sorted(p for p in lists.glob("*.json") if not p.name.startswith("."))
    if playlist:
        require(re.fullmatch(r"[a-zA-Z0-9_-]{1,48}\.json", playlist), "Укажите имя списка .json")
        choices = [lists / playlist]
    require(len(choices) <= 1, "Укажите нужный плейлист через --playlist имя.json")
    order = None
    if choices:
        data = metadata(choices[0])
        order = data.get("tracks")
        require(isinstance(order, list) and 1 <= len(order) <= 128 and all(map(number, order))
                and type(data.get("auto", False)) is bool, "Ошибка в плейлисте")
        ids = list(dict.fromkeys(order))
    else:
        ids = [p.name for p in (tree / "library").iterdir() if number(p.name) and p.is_dir()]
        require(len(ids) == 1, "Без плейлиста нужна ровно одна песня")

    result = []
    occurrences = {}
    for source in ids:
        folder = tree / "library" / source
        wav = folder / "audio.wav"
        require(not folder.is_symlink() and not wav.is_symlink() and wav.is_file(), f"Нет WAV {source}")
        size = wav.stat().st_size
        require(0 < size <= LIMIT, f"{source} — WAV должен быть не больше 1 ГиБ")
        channels, _ = btrack.inspect(wav)
        obj = metadata(folder / "track.json")
        artist = obj.get("artist", "")
        require(obj.get("id") == source and isinstance(artist, str) and
                type(obj.get("repeat", False)) is bool, f"Ошибка полей трека {source}")
        btrack.name(artist, 64)
        routes = obj.get("routes")
        require(isinstance(routes, list) and len(routes) == channels and
                all(type(n) is int and 0 <= n <= 255 for n in routes), f"Ошибка маршрутов {source}")
        track = dict(id=source, title=obj["title"], artist=artist, repeat=obj.get("repeat", False),
                     routes=routes)
        if "channels" in obj:
            labels = obj["channels"]
            require(isinstance(labels, list) and len(labels) == channels and
                    all(isinstance(s, str) and all(ord(c) >= 32 for c in s) for s in labels),
                    f"Ошибка подписей каналов {source}")
            track["channels"] = labels
        # Studio присваивает номера заново при каждом экспорте. Разные
        # позиции одной песни в плейлисте уже сведены к одному source.
        identity = {k: v for k, v in track.items() if k != "id"}
        digest = hashlib.sha256(b"T\0" + encode(identity) + b"\0")
        crc = 0
        with wav.open("rb") as f:
            for chunk in iter(lambda: f.read(1024 * 1024), b""):
                digest.update(chunk)
                crc = zlib.crc32(chunk, crc)
            require(f.tell() == size, "Изменился исходный WAV")
        fingerprint = digest.digest()
        ordinal = occurrences.get(fingerprint, 0)
        occurrences[fingerprint] = ordinal + 1
        digest.update(bytes([ordinal]))
        result.append(Item("T", digest.hexdigest()[:32], track, wav, size, crc))
    if order:
        meta = dict(title=data["title"], auto=data.get("auto", False), tracks=order)
        encode(meta)
        result.append(Item("P", "", meta))
    return result


def ask(port, request, timeout=120):
    port.send((request + "\n").encode("ascii"))
    return port.line(timeout)


def send_file(port, source, size, expected, reply):
    require(re.fullmatch(r"READY [0-9]+", reply), f"Нет готовности к записи — {reply}")
    sent, got, count, diff, _ = bt17a.transfer_171(port, source, size, bt17a.WINDOW + 32,
                                                  int(reply.split()[1]))
    checked = port.line()
    require(checked == f"CHECKED {expected:08X}" and count == size and
            diff is None and sent == got == expected, f"Сверка не прошла, смещение {diff}, {checked}")


def handshake(port):
    """До точного опознания платы не отправляем ни одного байта."""
    deadline = time.monotonic() + 5
    requested = False
    while True:
        # Строка статистики плеера длиннее 128 байт. Ограничения на
        # заголовки двоичного протокола остаются прежними.
        reply = port.line(deadline - time.monotonic(), 512, "utf-8")
        if reply == "BT17B/1":
            return reply
        if reply == "BT17C/1 READY":
            if not requested:
                port.send(b"U")
                requested = True
            continue
        if reply.startswith("BT17C/1 "):
            raise ValueError("Плеер занят или карта недоступна. Нажмите STOP, проверьте "
                             f"сохранение микса и microSD. Ответ — {reply}")
        if reply.startswith(("LIB ", "BT17C ", "MIX ", "TOUCH ", "DIAG ", "SELECT ",
                             "SKIP ", "ENC ")):
            continue
        raise ValueError(f"Нужна BT17B/1 или BT17C/1, плата ответила {reply!r}. Запись отменена")


def upload(port, items):
    hello = handshake(port)
    card = ask(port, "OPEN")
    if card == hello:
        card = port.line(120)
    require(re.fullmatch(r"CARD [0-9]+ [0-9]+ [0-9]+ [0-9]+ [A-F0-9]{8} T,P", card), card)
    _, free, cluster, tracks, lists, revision, _ = card.split()
    print(f"BT17B/1 · песен {tracks}, плейлистов {lists}, свободно {int(free)*int(cluster)} байт")
    targets = {}
    pending = []
    clusters = 0
    for item in items:
        meta = item.meta.copy()
        key = item.key
        if item.kind == "P":
            meta["tracks"] = [targets[i] for i in meta["tracks"]]
            key = hashlib.sha256(b"P\0" + encode(meta)).hexdigest()[:32]
        reply = ask(port, f"PLAN {item.kind} {key}", 300)
        parts = reply.split()
        require(len(parts) >= 3 and parts[1] == item.kind and number(parts[2]), reply)
        target = parts[2]
        if item.kind == "T":
            require(target not in targets.values(), "Повтор ID карты")
            targets[meta["id"]] = target
            meta["id"] = target
        raw = encode(meta)
        desc = f"{item.kind} {target} {item.size} {item.crc:08X} {len(raw)} {zlib.crc32(raw):08X}"
        if parts[0] == "HAVE":
            require(reply == "HAVE " + desc, "Содержимое сохранённой операции отличается")
            print(f"Уже проверено · {item.kind} {target}")
            continue
        require(reply == f"NEW {item.kind} {target}", reply)
        clusters += sum((n + int(cluster) - 1) // int(cluster) for n in (item.size, len(raw))) + 3
        pending.append((item, key, target, raw, desc))
    if pending:
        require(clusters + 2 <= int(free), "Недостаточно места для всего экспорта")
        reply = ask(port, f"BEGIN {revision} {clusters + 2}")
        require(reply == "GO", reply)
    for item, key, target, raw, desc in pending:
        print(f"Добавление {item.kind} {target} · {item.meta['title']} · {key}", flush=True)
        ready = ask(port, f"PUT {key} {desc}")
        if item.wav:
            with item.wav.open("rb") as src:
                send_file(port, src, item.size, item.crc, ready)
            ready = ask(port, "META")
        send_file(port, io.BytesIO(raw), len(raw), zlib.crc32(raw), ready)
        saved = ask(port, f"COMMIT {key}", 300)
        require(saved == f"SAVED {item.kind} {target}", saved)
        print(saved, flush=True)
    require(ask(port, "END") == "DONE", "Не подтверждено завершение. Повторите тот же экспорт")
    print(f"Готово · новых объектов {len(pending)}, уже на карте {len(items)-len(pending)}")
    return targets


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path, help="Папка BTRACK из экспорта Studio")
    parser.add_argument("--playlist", help="Имя списка, если в папке их несколько")
    parser.add_argument("--port", help="Путь /dev/cu.usbmodem…")
    parser.add_argument("--upload", action="store_true", help="Сохранить на карте через USB")
    args = parser.parse_args()
    items = prepare(args.folder, args.playlist)
    for item in items:
        print(item.kind, item.meta["title"], item.size, "байт WAV")
    if not args.upload:
        print("Экспорт проверен локально. Для добавления на карту укажите --upload.")
        return
    ports = sorted(glob.glob("/dev/cu.usbmodem*"))
    if not args.port and len(ports) != 1:
        parser.error("Укажите порт через --port, список — python3 tools/bt17a.py --list")
    with bt17a.connect(args.port or ports[0]) as port:
        upload(port, items)


if __name__ == "__main__":
    try:
        main()
    except bt17a.DeviceError as error:
        sys.exit(f"BT17B сообщает {error.code}. Проверьте уже сохранённые ID."
                 " После устранения причины повторите тот же экспорт.")
    except (ValueError, OSError, struct.error, termios.error, KeyboardInterrupt) as error:
        sys.exit(f"Передача остановлена — {error or 'отмена'}. Проверьте уже сохранённые ID."
                 " После устранения причины повторите тот же экспорт.")
