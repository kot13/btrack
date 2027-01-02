// BT17B/1 — отдельная прошивка переноса. При загрузке заменяет плеер.
#include <SdFat.h>
#include "Import.h"

void setup() {
  Serial.begin(115200);
  Serial.setTimeout(1000);
  initCRC();
}

void loop() {
  if (!Serial) return;
  Serial.print("BT17B/1\n");
  uint32_t start = millis();
  while (Serial && millis() - start < 1000) {
    if (!Serial.available()) continue;
    if (!line() || strcmp(input, "OPEN")) continue;
    const char *error = session();
    if (error) Serial.printf("ERR %s\n", error);
    else Serial.print("DONE\n");
    // До закрытия порта игнорируем хвост прерванного бинарного потока.
    while (Serial) { Serial.clear(); delay(10); }
    return;
  }
}
