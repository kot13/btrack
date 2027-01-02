#pragma once

// Сеанс возможен только при остановленном транспорте. Пока выполняется session(),
// цикл плеера не читает SD и не рисует кадры, а TrackSource не читает PCM.
namespace Usb17 {
static SdFs &card = SD.sdfs;
static_assert(sizeof(pcm) >= 262144 && sizeof(screen) >= 262176, "BT17B buffers");
static auto &batch = reinterpret_cast<uint8_t (&)[262144]>(pcm);
static auto &ahead = reinterpret_cast<uint8_t (&)[262176]>(screen);
#include "Import.h"

static const char *busy() {
  if (!sdReady) return "SD_INIT";
  const RunMode state = runState;
  if (state == PLAYING || state == PAUSED || (state == ENDED && !terminalReported) ||
      switching14 || ::pending != NONE11)
    return "PLAYER_BUSY";
  if (changed14 || writeError14) return "UNSAVED";
  return nullptr;
}

static void advertise() {
  const char *reason = busy();
  Serial.printf("BT17C/1 %s\n", reason ? reason : "READY");
}

static const char *transfer() {
  Serial.print("BT17B/1\n");
  if (!line(5000) || strcmp(input, "OPEN")) return "EXPECT_OPEN";
  return session();
}
}
