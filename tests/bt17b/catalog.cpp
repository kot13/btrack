#include "player.h"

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
