// Только для теста на Mac. Временный каталог вместо SD, PTY вместо USB.
#pragma once
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef BT17B_TEST
#include <dirent.h>
#include <string>
#endif

using std::min;
constexpr int FIFO_SDIO = 1;
using SdioConfig = int;

struct SdFs {
  bool begin(int) { return true; }
  bool exists(const char *p) { return access(p + 1, F_OK) == 0; }
  uint32_t freeClusterCount() { return getenv("FULL") ? 0 : clusterCount(); }
  uint32_t clusterCount() { return 1 << 20; }
  uint32_t bytesPerCluster() { return 4096; }
#ifdef BT17B_TEST
  bool mkdir(const char *p, bool) { return ::mkdir(p + 1, 0700) == 0; }
  bool rmdir(const char *p) { return ::rmdir(p + 1) == 0; }
  bool rename(const char *a, const char *b) {
    if (getenv("FAIL_RECEIPT") && strstr(b, ".ok")) return false;
    return !exists(b) && ::rename(a + 1, b + 1) == 0;
  }
#endif
  bool remove(const char *p) { return unlink(p + 1) == 0; }
};

struct FsFile {
  int fd = -1;
#ifdef BT17B_TEST
  DIR *dir = nullptr;
  std::string name;
  bool isDir() {struct stat st{}; return !fstat(fd, &st) && S_ISDIR(st.st_mode);}
  bool seekSet(uint32_t pos) { return lseek(fd, pos, SEEK_SET) == pos; }
  uint8_t getError() {return 0;}
  size_t getName(char *out, size_t n) {
    if (name.size() >= n) return 0;
    strcpy(out, name.c_str());
    return name.size();
  }
  bool openNext(FsFile *parent, int flags = O_RDONLY) {
    if (!parent->dir) parent->dir = fdopendir(dup(parent->fd));
    if (!parent->dir) return false;
    while (auto entry = readdir(parent->dir)) {
      name = entry->d_name;
      if (name == "." || name == "..") continue;
      fd = openat(parent->fd, name.c_str(), flags);
      return fd >= 0;
    }
    return false;
  }
  ~FsFile() { if (fd >= 0) close(); }
#endif
  bool open(const char *p, int flags) {
    fd = ::open(p + 1, flags, 0600);
    return fd >= 0;
  }
  bool isOpen() { return fd >= 0; }
  bool preAllocate(uint32_t size) {
    return !getenv("NO_EXTENT") && ftruncate(fd, size) == 0;
  }
  bool close() {
#ifdef BT17B_TEST
    if (dir) { closedir(dir); dir = nullptr; }
#endif
    int rc = ::close(fd); fd = -1; return rc == 0;
  }
  bool sync() { return fsync(fd) == 0; }
  uint64_t fileSize() { struct stat st; fstat(fd, &st); return st.st_size; }
  int read(void *p, size_t n) { return ::read(fd, p, n); }
  size_t write(const void *p, size_t n) {
    if (getenv("SD_STALL") && lseek(fd, 0, SEEK_CUR) == 0) usleep(4300000);
    if (getenv("SLOW_SD")) usleep(500);
    return ::write(fd, p, getenv("SHORT_WRITE") ? n - 1 : n);
  }
};

uint32_t millis() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
uint32_t micros() {
  using namespace std::chrono;
  return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}
void delay(int ms) { usleep(ms * 1000); }

struct {
  int fd;
  void begin(int) {}
  void setTimeout(int) {}
  operator bool() { return true; }
  // На macOS FIONREAD на ведущем конце PTY может вернуть ноль при наличии данных.
  char pending[4096];
  size_t cursor = 0, end = 0;
  int available() {
    if (cursor == end) {
      pollfd p{fd, POLLIN, 0};
      if (poll(&p, 1, 1) <= 0) return getenv("STALE_COUNT") ? 1 : 0;
      auto n = ::read(fd, pending, sizeof pending);
      if (n <= 0) return 0;
      cursor = 0;
      end = n;
    }
    return end - cursor + (getenv("STALE_COUNT") ? 1 : 0);
  }
  void clear() {
    while (available() && cursor < end) cursor = end;
  }
  int read() {
    available();
    return cursor < end ? uint8_t(pending[cursor++]) : -1;
  }
  size_t readBytes(char *s, size_t n) {
    size_t i = min(n, end - cursor);
    memcpy(s, pending + cursor, i);
    cursor += i;
    while (i < n) {
      pollfd p{fd, POLLIN, 0};
      if (poll(&p, 1, getenv("FAST_TIMEOUT") ? 200 : 10000) <= 0) break;
      auto r = ::read(fd, s + i, n - i);
      if (r <= 0) break;
      i += r;
    }
    return i;
  }
  size_t write(const void *s, size_t n) {
    size_t i = 0;
    while (i < n) {
      auto r = ::write(fd, (const char *)s + i, n - i);
      if (r <= 0) break;
      i += r;
    }
    return i;
  }
  void print(const char *s) { write(s, strlen(s)); }
  template<class... T> void printf(const char *format, T... args) {
    char text[96];
    snprintf(text, sizeof(text), format, args...);
    print(text);
  }
} Serial;

int usb_serial_read(void *target, uint32_t length) {
  size_t used = 0;
  while (used < length) {
    if (Serial.cursor == Serial.end) {
      pollfd p{Serial.fd, POLLIN, 0};
      if (poll(&p, 1, 0) <= 0) break;
      Serial.available();
    }
    size_t n = min(length - used, Serial.end - Serial.cursor);
    if (!n) break;
    memcpy(static_cast<char *>(target) + used, Serial.pending + Serial.cursor, n);
    Serial.cursor += n;
    used += n;
  }
  return used;
}
