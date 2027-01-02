#pragma once
static char path[96];
static constexpr uint32_t limitBytes = 1024u * 1024 * 1024;
static constexpr uint32_t blockBytes = 64 * 1024;
#ifndef BTRACK_USB
static SdFs card;
alignas(32) static uint8_t batch[4 * blockBytes];
#ifdef __IMXRT1062__
DMAMEM
#endif
static uint8_t ahead[sizeof(batch) + 32];  // группа, заголовок и таблица CRC
#endif
static uint32_t crcTable[4][256];

static void initCRC() {
  for (uint32_t i = 0; i < 256; ++i) {
    uint32_t c = i;
    for (int bit = 0; bit < 8; ++bit)
      c = (c >> 1) ^ ((c & 1) ? 0xEDB88320u : 0u);
    crcTable[0][i] = c;
  }
  for (int k = 1; k < 4; ++k) {
    for (uint32_t i = 0; i < 256; ++i) {
      uint32_t c = crcTable[k - 1][i];
      crcTable[k][i] = crcTable[0][c & 255] ^ (c >> 8);
    }
  }
}

#include "Transfer.h"
#include "Format.h"

static char input[120];
static bool line(uint32_t timeout = 300000) {
  size_t n = 0;
  uint32_t start = millis();
  while (Serial && millis() - start < timeout) {
    int c = Serial.read();
    if (c < 0) continue;
    if (c == '\n') {
      input[n] = 0;
      return n != 0;
    }
    if (c < 32 || c > 126 || n >= sizeof(input) - 1) return false;
    input[n++] = char(c);
  }
  return false;
}

static bool keyOK(const char *s) {
  return strlen(s) == 32 && strspn(s, "0123456789abcdef") == 32;
}

static bool idOK(const char *s) {
  return strlen(s) == 4 && strspn(s, "0123456789") == 4;
}

static bool isFolder(const char *p) {
  FsFile f;
  if (!f.open(p, O_RDONLY)) return false;
  bool dir = f.isDir();
  return f.close() && dir;
}

static const char library[] = "/BTRACK/library";
static const char playlists[] = "/BTRACK/playlists";
static const char pending[] = "/BT17B/PENDING.BIN";

struct Catalog {
  unsigned tracks = 0, lists = 0, high = 0;
  uint32_t revision = 0;
  bool scanDir(const char *name, bool songs) {
    FsFile dir, child;
    if (!dir.open(name, O_RDONLY) || !dir.isDir()) return false;
    char entry[768];
    while (child.openNext(&dir, O_RDONLY)) {
      bool folder = child.isDir();
      if (!child.getName(entry, sizeof(entry)) || !child.close()) return false;
      if (*entry == '.') continue;
      const char *ext = strrchr(entry, '.');
      if (songs && folder && idOK(entry)) {
        ++tracks;
        unsigned n = atoi(entry);
        if (n > high) high = n;
      }
      if (!songs && !folder && ext && !strcasecmp(ext, ".json")) ++lists;
      revision = crc32Block((const uint8_t *)entry, strlen(entry) + 1, revision);
    }
    return !dir.getError() && dir.close();
  }
  bool scan() {
    *this = Catalog{};
    return scanDir(library, true) && scanDir(playlists, false) && tracks <= 256 && lists <= 24;
  }
};
static Catalog catalog;

struct Target {
  char key[33];
  char type;
  char id[5];
  bool song() const { return type == 'T'; }
  void destination(char *out) const {
    if (song()) snprintf(out, 96, "%s/%s", library, id);
    else snprintf(out, 96, "%s/usb%s.json", playlists, id);
  }
  void temporary(char *out) const { snprintf(out, 96, "/BT17B/%s.tmp", key); }
  void receipt(char *out) const { snprintf(out, 96, "/BT17B/%s.ok", key); }
};

struct Record {
  uint32_t magic;
  Target target;
  uint32_t wavSize, wavCRC, jsonSize, jsonCRC;
  uint32_t check;
  uint32_t checksum() const {
    return crc32Block((const uint8_t *)this, offsetof(Record, check));
  }
  bool sane() const {
    return magic == 0x31425442 && !target.key[32] && !target.id[4] &&
           keyOK(target.key) && idOK(target.id) && atoi(target.id) > 0 &&
           jsonSize && jsonSize <= 8192 &&
           (target.song() ? (wavSize && wavSize <= limitBytes) :
            (target.type == 'P' && !wavSize && !wavCRC));
  }
  bool load(const char *name) {
    FsFile f;
    if (!f.open(name, O_RDONLY)) return false;
    bool ok = f.fileSize() == sizeof(*this) && f.read(this, sizeof(*this)) == int(sizeof(*this));
    return f.close() && ok && sane() && check == checksum();
  }
  bool journal() {
    FsFile f;
    check = checksum();
    if (!f.open(pending, O_WRONLY | O_CREAT | O_EXCL)) return false;
    bool ok = f.write(this, sizeof(*this)) == sizeof(*this) && f.sync();
    bool closed = f.close();
    if (!ok || !closed) card.remove(pending);
    return ok && closed;
  }
};

static Target plan[129];
static unsigned countPlan, newTracks;
static bool hasPlaylist;
static bool have[129];

static bool knownTrack(const char *id) {
  if (!idOK(id)) return false;
  for (unsigned i = 0; i < countPlan; ++i)
    if (have[i] && plan[i].song() && !strcmp(id, plan[i].id)) return true;
  return false;
}

static bool storedTrack(const char *id) {
  if (!idOK(id)) return false;
  char p[96];
  snprintf(p, sizeof(p), "%s/%s/audio.wav", library, id);
  if (!card.exists(p)) return false;
  snprintf(p, sizeof(p), "%s/%s/track.json", library, id);
  return card.exists(p);
}

static bool checksumFile(FsFile &f, uint32_t size, uint32_t expected) {
  if (f.fileSize() != size || !f.seekSet(0)) return false;
  uint32_t crc = 0;
  while (size) {
    uint32_t n = min(size, uint32_t(sizeof(batch)));
    if (f.read(batch, n) != int(n)) return false;
    crc = crc32Block(batch, n, crc);
    size -= n;
  }
  return crc == expected && f.seekSet(0);
}

// В момент публикации полный файл уже прочитан через GET2. После перезапуска
// или при повторном импорте сверяем содержимое заново, включая WAV.
static bool validate(const Record &r, bool staged, bool recovery = false) {
  char base[96];
  if (staged) r.target.temporary(base);
  else r.target.destination(base);
  FsFile f;
  uint32_t channels = 0;
  if (r.target.song()) {
    snprintf(path, sizeof(path), "%.70s/audio.wav", base);
    if (!f.open(path, O_RDONLY)) return false;
    bool valid = f.fileSize() == r.wavSize && (staged || checksumFile(f, r.wavSize, r.wavCRC))
                 && !parseWave(f, channels);
    if (!f.close() || !valid) return false;
    snprintf(path, sizeof(path), "%.70s/track.json", base);
  } else strcpy(path, base);
  if (!f.open(path, O_RDONLY)) return false;
  bool ok = checksumFile(f, r.jsonSize, r.jsonCRC) && load14(f);
  if (!f.close() || !ok) return false;
  return r.target.song() ? validTrack(r.target.id, channels)
                         : validPlaylist(recovery ? storedTrack : knownTrack);
}

// Сначала просматриваем весь временный объект. Любое постороннее имя
// требует проверки человеком до удаления первого файла или переноса папки.
static bool ownsStage(const Record &r, const char *temp) {
  FsFile dir, child;
  if (!dir.open(temp, O_RDONLY)) return false;
  if (!r.target.song()) {
    bool ok = !dir.isDir() && dir.fileSize() <= r.jsonSize;
    return dir.close() && ok;
  }
  if (!dir.isDir()) { dir.close(); return false; }
  char name[64];
  bool ok = true;
  while (ok && child.openNext(&dir, O_RDONLY)) {
    ok = child.getName(name, sizeof(name)) && !child.isDir() &&
         ((!strcasecmp(name, "audio.wav") && child.fileSize() <= r.wavSize) ||
          (!strcasecmp(name, "track.json") && child.fileSize() <= r.jsonSize));
    if (!child.close()) ok = false;
  }
  ok = ok && !dir.getError();
  return dir.close() && ok;
}

// Временные пути генерирует только плата. Чужие файлы, папки библиотеки и
// объекты с повреждённой записью журнала не удаляем.
static bool discard(const Record &r) {
  char temp[96], dest[96];
  r.target.temporary(temp);
  r.target.destination(dest);
  if (card.exists(dest)) return false;
  if (card.exists(temp)) {
    if (!ownsStage(r, temp)) return false;
    if (r.target.song()) {
      for (const char *leaf : {"audio.wav", "track.json"}) {
        snprintf(path, sizeof(path), "%.70s/%s", temp, leaf);
        if (card.exists(path) && !card.remove(path)) return false;
      }
      if (!card.rmdir(temp)) return false;
    } else if (!card.remove(temp)) return false;
  }
  return card.remove(pending);
}

static bool finish(const Record &r, bool recovery) {
  char dest[96], ok[96], temp[96];
  r.target.destination(dest);
  r.target.temporary(temp);
  r.target.receipt(ok);
  if (card.exists(temp) || card.exists(ok) || !validate(r, false, recovery)) return false;
  Catalog after;
  if (!after.scan()) return false;
  if (!recovery && (after.tracks != catalog.tracks + r.target.song() ||
                    after.lists != catalog.lists + !r.target.song())) return false;
  catalog = after;
  return card.rename(pending, ok);
}

static bool recover() {
  if (!card.exists(pending)) return true;
  Record r{};
  if (!r.load(pending)) return false;
  char dest[96], ok[96];
  r.target.destination(dest);
  r.target.receipt(ok);
  if (card.exists(ok)) return false;
  if (card.exists(dest)) return finish(r, true);
  return discard(r);
}

static const char *reserve(char type, const char *key) {
  if ((type != 'T' && type != 'P') || !keyOK(key) || countPlan >= 129 || hasPlaylist ||
      (type == 'T' && countPlan >= 128) || (type == 'P' && !countPlan)) return "BAD_PLAN";
  for (unsigned i = 0; i < countPlan; ++i)
    if (!strcmp(key, plan[i].key)) return "DUP_KEY";
  Target &t = plan[countPlan];
  t = Target{};
  strcpy(t.key, key);
  t.type = type;
  char p[96];
  t.receipt(p);
  have[countPlan] = card.exists(p);
  if (have[countPlan]) {
    Record r{};
    if (!r.load(p) || r.target.type != type || strcmp(key, r.target.key) ||
        !validate(r, false)) return "STALE";
    t = r.target;
    Serial.printf("HAVE %c %s %lu %08lX %lu %08lX\n", type, t.id, (unsigned long)r.wavSize,
                  (unsigned long)r.wavCRC, (unsigned long)r.jsonSize, (unsigned long)r.jsonCRC);
  } else {
    if ((t.song() && catalog.tracks + newTracks >= 256) ||
        (!t.song() && catalog.lists >= 24)) return "CATALOG_FULL";
    unsigned n = t.song() ? catalog.high + newTracks : 0;
    do {
      if (++n > 9999) return "ID_FULL";
      snprintf(t.id, sizeof(t.id), "%04u", n);
      t.destination(p);
    } while (card.exists(p) && !t.song());
    if (card.exists(p)) return "CONFLICT";
    if (t.song()) ++newTracks;
    Serial.printf("NEW %c %s\n", type, t.id);
  }
  hasPlaylist = !t.song();
  ++countPlan;
  return nullptr;
}

static bool numeric(const char *s, uint32_t &out, bool hex = false) {
  if (!s || !*s || (hex && strlen(s) != 8)) return false;
  uint64_t n = 0;
  while (*s) {
    unsigned char c = *s++;
    if (c >= '0' && c <= '9') c -= '0';
    else if (hex && c >= 'A' && c <= 'F') c = c - 'A' + 10;
    else return false;
    n = n * (hex ? 16 : 10) + c;
    if (n > UINT32_MAX) return false;
  }
  out = uint32_t(n);
  return true;
}

static const char *receiveFile(uint32_t size, uint32_t expected) {
  FsFile file;
  if (!file.open(path, O_WRONLY | O_CREAT | O_EXCL)) return "SD_CREATE";
  uint32_t crc = 0;
  const char *error = Transfer(file, size).run(crc);
  if (file.isOpen() && !file.close()) return "SD_CLOSE";
  if (error) return error;
  if (crc != expected) return "FILE_CRC";
  Serial.printf("CHECKED %08lX\n", (unsigned long)crc);
  return nullptr;
}

static const char *stage(const Record &r, const char *temp) {
  if (r.target.song()) {
    if (!card.mkdir(temp, false)) return "SD_MKDIR";
    snprintf(path, sizeof(path), "%.70s/audio.wav", temp);
    const char *error = receiveFile(r.wavSize, r.wavCRC);
    if (error) return error;
    if (!line() || strcmp(input, "META")) return "EXPECT_META";
    snprintf(path, sizeof(path), "%.70s/track.json", temp);
  } else strcpy(path, temp);
  const char *error = receiveFile(r.jsonSize, r.jsonCRC);
  if (error) return error;
  if (!line() || strncmp(input, "COMMIT ", 7) || strcmp(input + 7, r.target.key))
    return "EXPECT_COMMIT";
  if (!validate(r, true)) return "FORMAT";
  return nullptr;
}

static const char *publish(unsigned index, char **args) {
  Record r{};
  r.magic = 0x31425442;
  r.target = plan[index];
  if (strcmp(args[1], r.target.key) || args[2][0] != r.target.type || args[2][1] ||
      strcmp(args[3], r.target.id) || !numeric(args[4], r.wavSize) ||
      !numeric(args[5], r.wavCRC, true) || !numeric(args[6], r.jsonSize) ||
      !numeric(args[7], r.jsonCRC, true) || !r.sane()) return "BAD_PUT";
  char temp[96], dest[96], ok[96];
  r.target.temporary(temp);
  r.target.destination(dest);
  r.target.receipt(ok);
  if (card.exists(temp) || card.exists(dest) || card.exists(ok)) return "CONFLICT";
  if (!r.journal()) return "SD_JOURNAL";
  const char *error = stage(r, temp);
  if (error) return discard(r) ? error : "SD_CLEANUP";
  // После попытки переноса возможны два имени одного объекта. Удалять их нельзя.
  if (!ownsStage(r, temp) || card.exists(dest) ||
      !card.rename(temp, dest) || !finish(r, false)) return "RECOVERY";
  have[index] = true;
  Serial.printf("SAVED %c %s\n", r.target.type, r.target.id);
  return nullptr;
}

static const char *session() {
  countPlan = newTracks = 0;
  hasPlaylist = false;
#ifndef BTRACK_USB
  if (!card.begin(SdioConfig(FIFO_SDIO))) return "SD_INIT";
#endif
  if (!isFolder(library) || !isFolder(playlists)) return "CARD_LAYOUT";
  if (!recover()) return "RECOVERY";
  if (!catalog.scan()) return "CATALOG";
  uint32_t freeCount = card.freeClusterCount();
  if (freeCount > card.clusterCount()) return "SD_SPACE";
  Serial.printf("CARD %lu %lu %u %u %08lX T,P\n", (unsigned long)freeCount,
                (unsigned long)card.bytesPerCluster(), catalog.tracks, catalog.lists,
                (unsigned long)catalog.revision);
  bool begun = false;
  unsigned index = 0;
  while (line()) {
    char *args[9], *save = nullptr;
    unsigned n = 0;
    for (char *s = strtok_r(input, " ", &save); s && n < 9; s = strtok_r(nullptr, " ", &save))
      args[n++] = s;
    while (index < countPlan && have[index]) ++index;
    if (n == 1 && !strcmp(args[0], "END"))
      return index == countPlan ? nullptr : "INCOMPLETE";
    if (!begun && n == 3 && !strcmp(args[0], "PLAN") && strlen(args[1]) == 1) {
      const char *error = reserve(args[1][0], args[2]);
      if (error) return error;
    } else if (!begun && n == 3 && !strcmp(args[0], "BEGIN")) {
      uint32_t rev, required;
      if (!numeric(args[1], rev, true) || !numeric(args[2], required) || !required ||
          index == countPlan) return "BAD_BEGIN";
      if (required > freeCount) return "NO_SPACE";
      if (rev != catalog.revision || !catalog.scan() || rev != catalog.revision) return "CHANGED";
      if (!isFolder("/BT17B") && !card.mkdir("/BT17B", false)) return "SD_MKDIR";
      begun = true;
      Serial.print("GO\n");
    } else if (begun && index < countPlan && n == 8 && !strcmp(args[0], "PUT")) {
      const char *error = publish(index, args);
      if (error) return error;
    } else return "COMMAND";
  }
  return "DISCONNECTED";
}
