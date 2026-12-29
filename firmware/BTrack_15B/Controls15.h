#pragma once
// Capture transitions during SD reads. Only committed detents reach the UI.
namespace Panel15 {
constexpr int direction=-1; // BT15A first five detents gave -20
constexpr uint8_t pins[]={24,25,26,27,30};
struct Button { bool raw,stable; uint32_t since,pressed; };
static Button keys[5];
static volatile int steps;
static volatile unsigned invalid;
static uint8_t prev;
static int partial;
static uint8_t ab(){return (digitalReadFast(28)<<1)|digitalReadFast(29);}
static void edge(){
  static const int8_t delta[]={0,1,-1,0,-1,0,0,1,1,0,0,-1,0,-1,1,0};
  uint8_t cur=ab();
  if((cur^prev)==3){partial=0;++invalid;}
  else partial+=direction*delta[(prev<<2)|cur];
  prev=cur;
  if(cur==3){
    if(partial==4||partial==-4)steps+=partial/4;
    partial=0;
  }
}
static void begin(){
  for(auto pin:pins)pinMode(pin,INPUT_PULLUP);
  pinMode(28,INPUT_PULLUP);pinMode(29,INPUT_PULLUP);
  delay(2);prev=ab();
  attachInterrupt(28,edge,CHANGE);attachInterrupt(29,edge,CHANGE);
}
static void rotate(int n){
  if(mixPage){
    if(edit15)drag13(bus15,atten[bus15]-3*n);
    else bus15=constrain(bus15+n,0,6);
  }else if(page14){
    int count=count14();if(!count)return;
    row15=constrain(row15+n,0,count-1);
    offset14=row15/4*4;paint14=true;
  }else{
    tab15=constrain(tab15+n,0,3);paint14=true;
  }
}
static void click(bool held){
  if(held){
    if(page14==3){browsePage14(2);row15=browse14;offset14=row15/4*4;}
    else player14();
  }else if(mixPage)edit15=!edit15;
  else if(page14){
    if(row15>=offset14&&row15<offset14+4&&row15<count14())
      navAction14(40+row15-offset14);
  }else navAction14(30+tab15);
}
static void poll(){
  noInterrupts();int n=steps;steps=0;interrupts();
  if(n)rotate(n);
  uint32_t now=millis();
  unsigned events=0;
  for(unsigned i=0;i<5;i++){
    Button &k=keys[i];
    bool pressed=digitalRead(pins[i])==LOW;
    if(pressed!=k.raw){k.raw=pressed;k.since=now;}
    if(k.stable==pressed||now-k.since<20)continue;
    k.stable=pressed;
    if(pressed){k.pressed=now;if(i!=4)events|=1u<<i;}
    else if(i==4)events|=now-k.pressed>=700?32:16;
  }
  if(events&2)transport(2);
  else if(events&1)transport(runState==PLAYING?1:0);
  else if(events&4)navAction14(34);
  else if(events&8)navAction14(35);
  else if(events&48)click(events&32);
}
}
