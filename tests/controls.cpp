#include <cassert>
#include <cstdint>
#include <algorithm>
#define constrain(x,y,z) std::clamp(x,y,z)
#define LOW 0
#define CHANGE 1
#define INPUT_PULLUP 2
int a=3,now,tab15=1,bus15,row15,offset14,page14,browse14,atten[7],runState,PLAYING=1,act=-1,events;
bool mixPage,edit15,paint14;
int digitalReadFast(int n){return n==28?a>>1:a&1;}
int mask;
int digitalRead(int n){return !(mask&(1<<(n-24)));}
void pinMode(int,int){}void delay(int){}void attachInterrupt(int,void(*)(),int){}
void noInterrupts(){}void interrupts(){}int millis(){return now;}
void drag13(int i,int v){atten[i]=v;}int count14(){return 7;}
void browsePage14(int n){page14=n;}void player14(){page14=0;mixPage=false;}
void navAction14(int k){act=k;events++;}void transport(int k){navAction14(k);}
#include "Controls15.h"
using namespace Panel15;
void edgeTest(int v){a=v;edge();poll();}
int main(){
begin();page14=1;
for(int i=1;i<=5;i++){edgeTest(1);now+=80;assert(row15==i-1);edgeTest(0);edgeTest(2);edgeTest(3);assert(row15==i);}
assert(offset14==4);click(false);assert(act==41);
for(int i=5;i;i--){edgeTest(2);now+=80;assert(row15==i);edgeTest(0);edgeTest(1);edgeTest(3);assert(row15==i-1);}
assert(!invalid);
for(int i=0;i<4;i++){events=0;mask=1<<i;poll();now+=21;poll();now+=800;poll();mask=0;poll();now+=21;poll();assert(events==1);}
page14=0;mixPage=true;rotate(2);assert(bus15==2);click(false);rotate(-1);assert(atten[2]==3);click(true);assert(!mixPage);}
