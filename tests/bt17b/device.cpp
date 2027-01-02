#define BT17B_TEST
#include "../../diagnostics/BTrack_17B_USB/BTrack_17B_USB.ino"

int main(int argc, char **argv) {
  if (argc != 2) return 1;
  Serial.fd = atoi(argv[1]);
  setup();
  for (;;) loop();
}
