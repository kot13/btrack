#pragma once

namespace Usb17 {
// Список может сменить номер после сортировки. При потере контекста
// оставляем ту же песню в библиотеке, без автоматического запуска.
static void reload() {
  char id[5] = {}, title[81] = {}, ids[128][5];
  int count = 0;
  if (current14 >= 0) strcpy(id, songs[current14].id);
  if (list14 >= 0) {
    strcpy(title, lists[list14].title);
    count = size14(list14);
    for (int i = 0; i < count; ++i) strcpy(ids[i], songs[resolve14(list14, i)].id);
  }
  const int position = index14;
  const bool advance = auto14;
  ns = nl = skips = index14 = offset14 = row15 = 0;
  current14 = list14 = browse14 = -1;
  auto14 = repeat10 = false;
  player14();
  if (sdReady) scan14(!usbActive);
  hardwareOK = sdReady && codecReady && ns;
  if (!hardwareOK) {
    fault = !sdReady ? "SD_INIT" : !codecReady ? "CODEC" : "NO TRACKS";
    runState = FAILED;
    return;
  }
  int track = lookup14(id);
  if (*title && track >= 0) {
    for (int i = 0; i < nl; ++i) {
      if (strcmp(title, lists[i].title) || count != size14(i)) continue;
      int j = 0;
      while (j < count && !strcmp(ids[j], songs[resolve14(i, j)].id)) ++j;
      if (j == count && position >= 0 && position < count && resolve14(i, position) == track) {
        auto14 = advance;
        select14(i, position);
        return;
      }
    }
  }
  select14(-1, track < 0 ? index14 : track);
}

// Удержание кнопки или касание во время обмена не должно запускать PLAY.
static void releasePanel() {
  using namespace Panel15;
  static uint32_t since = 0;
  bool free = digitalRead(PEN_IRQ) != LOW;
  for (int pin : pins) if (digitalRead(pin) == LOW) free = false;
  if (!free) { since = 0; return; }
  if (!since) since = millis();
  if (millis() - since < 50) return;
  since = 0;
  noInterrupts();
  steps = partial = 0;
  prev = ab();
  interrupts();
  for (auto &k : keys) k = Button{};
  waitRelease = false;
}

static void run() {
  if (const char *reason = busy()) {
    Serial.printf("ERR %s\n", reason);
    return;
  }
  usbActive = true;
  halt10();
  rect(0, 0, 480, 320, bg);
  label(60, 94, "USB TRANSFER", 5, mint);
  label(96, 166, "DO NOT DISCONNECT", 3, white);
  label(156, 222, "BT17C/1", 4, muted);
  for (int i = 0; i < 640; ++i) flushRow();
  const char *error = transfer();
  // Перечитать даже при обрыве после SAVED первой песни.
  reload();
  usbActive = false;
  waitRelease = true;
  drawUI();
  if (error) {
    Serial.printf("ERR %s\n", error);
    discardUsb = bool(Serial);
  } else Serial.print("DONE\n");
}
}
