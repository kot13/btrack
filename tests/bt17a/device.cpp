#ifdef BT17A1
#include "../../diagnostics/BTrack_17A1_USB/BTrack_17A1_USB.ino"
#else
#include "../../diagnostics/BTrack_17A_USB/BTrack_17A_USB.ino"
#endif

int main(int argc, char **argv) {
  if (argc != 2) return 1;
  Serial.fd = atoi(argv[1]);
  setup();
  for (;;) loop();
}
