// Настоящие обработчики сеанса и каталог. Модель панели и кодека для PTY.
#define BT17B_TEST
#define BTRACK_USB
#include <SdFat.h>
#include "../bt17b/player.h"

static uint16_t screen[320][480];
static bool sdReady=true, codecReady=true, hardwareOK=true, usbActive, discardUsb, waitRelease;
static bool terminalReported, switching14, changed14, writeError14, repeat10;
static int row15, offset14, browse14;
enum Request {NONE11,STOP11} pending;
#include "../../firmware/BTrack_17C/UsbSession.h"

constexpr int LOW=0, PEN_IRQ=4, bg=0, mint=1, white=2, muted=3;
int digitalRead(int) { return 1; }
void noInterrupts() {}
void interrupts() {}
namespace Panel15 {
  struct Button {};
  Button keys[5];
  int pins[5], steps, partial, prev;
  int ab() { return 0; }
}
void player14() {}
void halt10() { runState=READY; frames=consumed=published=0; }
void select14(int list,int pos) {
  halt10();
  list14=list;
  index14=pos;
  current14=resolve14(list,pos);
  frames=songs[current14].length;
}
void drawUI() {}
void rect(int,int,int,int,int) {}
void label(int,int,const char*,int,int) {}
void flushRow() {}
#include "../../firmware/BTrack_17C/UsbMode.h"

int main(int argc, char **argv) {
  if(argc!=2) return 1;
  Serial.fd=atoi(argv[1]);
  Usb17::initCRC();
  Usb17::reload();
  if (getenv("LIST") && nl) select14(0,0);
  if (getenv("PLAY")) runState=PLAYING;
  if (getenv("PAUSE")) runState=PAUSED;
  if (getenv("DIRTY")) changed14=true;
  if (getenv("SWITCH")) switching14=true;
  if (getenv("STOPPING")) pending=STOP11;
  if (getenv("NO_SD")) sdReady=false;
  Usb17::advertise();
  Serial.print("BT17C READY run=0\n");
  for (;;) {
    int c=Serial.read();
    if (c=='U') Usb17::run();
    if (c=='?') {
      Serial.printf("STATUS %d %d %d %s %d %d %d\n",ns,nl,skips,
                   current14<0?"-":songs[current14].id,list14+1,index14+1,int(runState));
      Usb17::advertise();
    }
  }
}
