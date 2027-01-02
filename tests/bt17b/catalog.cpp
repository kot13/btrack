// Контрольная загрузка дерева после импорта кодом BT15B, без аудио и железа.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
namespace fs = std::filesystem;
struct File {
  fs::path path;
  fs::directory_iterator it;
  std::ifstream stream;
  std::string leaf;
  File() = default;
  explicit File(fs::path p) : path(p), leaf(p.filename().string()) {
    if (isDirectory()) it = fs::directory_iterator(p);
    else stream.open(p, std::ios::binary);
  }
  bool isDirectory() const { return fs::is_directory(path); }
  explicit operator bool() const { return stream.is_open() || isDirectory(); }
  size_t size() const { return fs::file_size(path); }
  const char *name() const { return leaf.c_str(); }
  void close() { if (stream.is_open()) stream.close(); }
  bool seek(size_t p) { return bool(stream.seekg(p)); }
  int read(void *data, size_t n) {
    stream.read(static_cast<char *>(data), n);
    return stream.gcount();
  }
  File openNextFile() {
    if (it == fs::directory_iterator()) return File();
    auto child = it->path();
    ++it;
    return File(child);
  }
};
struct {
  File open(const char *p) { return File(fs::path(p).relative_path()); }
} SD;
struct { decltype(&std::printf) printf = std::printf; } Serial;
#define DMAMEM
constexpr unsigned AUDIO_BLOCK_SAMPLES = 128;
unsigned micros() { return 0; }
struct audio_block_t { int16_t data[AUDIO_BLOCK_SAMPLES]; };
struct AudioStream {
  AudioStream(int, void*) {}
  virtual void update() = 0;
  audio_block_t *allocate() { return nullptr; }
  void release(audio_block_t*) {}
  void transmit(audio_block_t*, int) {}
};
#include "../../firmware/BTrack_15B/Engine.h"
#include "../../firmware/BTrack_15B/Catalog.h"

int main() {
  scan14();
  printf("LIB tracks=%d playlists=%d skipped=%d\n", ns, nl, skips);
  for (int i = 0; i < ns; ++i)
    printf("%s %d CH last=%u\n", songs[i].id, songs[i].ch, songs[i].route[songs[i].ch - 1]);
  for (int i = 0; i < nl; ++i) {
    printf("%s auto=%d", lists[i].title, lists[i].advance);
    for (int pos = 0; pos < size14(i); ++pos)
      printf(" %s", songs[resolve14(i, pos)].id);
    printf("\n");
  }
  return skips != 0;
}
