// BTrack 15A | standalone Teensy 4.1 controls test | USB Serial
// Switches to common GND, no external voltage. No SD, LCD or audio setup.
#include <Arduino.h>
struct Key15 {
  uint8_t pin;
  const char *name;
  bool raw=false, down=false, held=false;
  uint32_t changed=0, pressed=0, count=0;
};
Key15 keys15[]={{24,"PLAY"},{25,"STOP"},{26,"PREV"},{27,"NEXT"},{30,"ENC_SW"}};
constexpr uint8_t encA=28,encB=29;
uint8_t lastAB;
int32_t ticks=0,reported=0;
uint32_t invalid=0,lastEdge=0,lastStatus=0;
bool moved=false;
uint8_t readAB(){
  return (digitalRead(encA)<<1)|digitalRead(encB);
}
void status15(){
  if(!Serial)return;
  Serial.print("BT15A");
  for(auto &k:keys15)Serial.printf(" %s=%d",k.name,int(k.down));
  Serial.printf(" AB=%d%d ticks=%ld invalid=%lu\n",lastAB>>1,lastAB&1,(long)ticks,(unsigned long)invalid);
}
void setup(){
  Serial.begin(115200);
  for(auto &k:keys15)pinMode(k.pin,INPUT_PULLUP);
  pinMode(encA,INPUT_PULLUP);pinMode(encB,INPUT_PULLUP);
  delay(10);lastAB=readAB();
}
void loop(){
  uint32_t now=millis();
  const int8_t delta[]={0,1,-1,0,-1,0,0,1,1,0,0,-1,0,-1,1,0};
  uint8_t ab=readAB();
  if(ab!=lastAB){
    if((ab^lastAB)==3)++invalid;
    ticks+=delta[(lastAB<<2)|ab];lastAB=ab;
    lastEdge=now;moved=true;
  }
  for(auto &k:keys15){
    bool raw=digitalRead(k.pin)==LOW;
    if(raw!=k.raw){k.changed=now;k.raw=raw;}
    if(k.down!=raw && now-k.changed>=20){
      k.down=raw;
      if(raw){
        k.held=false;k.pressed=now;++k.count;
        if(Serial)Serial.printf("%s DOWN #%lu\n",k.name,(unsigned long)k.count);
      }else if(Serial)Serial.printf("%s UP %lu ms\n",k.name,(unsigned long)(now-k.pressed));
    }
    if(k.down&&!k.held&&now-k.pressed>=700){
      k.held=true;if(Serial)Serial.printf("%s HOLD\n",k.name);
    }
  }
  if(moved&&now-lastEdge>=50){
    moved=false;
    if(Serial)Serial.printf("ENC delta=%+ld ticks=%ld invalid=%lu\n",(long)(ticks-reported),(long)ticks,(unsigned long)invalid);
    reported=ticks;
  }
  if(Serial.available()){
    int cmd=Serial.read();
    if(cmd=='z'){ticks=reported=0;invalid=0;moved=false;}
    if(cmd=='?'||cmd=='z')status15();
  }
  if(now-lastStatus>=2000){lastStatus=now;status15();}
}
