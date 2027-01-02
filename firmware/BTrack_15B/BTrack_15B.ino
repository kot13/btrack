// Teensy 4.1 + CS42448, BTrack player 15B. USB Serial, no autoplay.
#include <XPT2046_Touchscreen.h>
#include <Audio.h>
#include <Wire.h>
#include <SPI.h>
#include <SD.h>
#include "Engine.h"
#include "Catalog.h"
#include "Memory14.h"

TrackSource source10;
AudioAmplifier phonesL,phonesR;
AudioOutputTDM tdm;
AudioControlCS42448 codec;
AudioConnection c1(source10,0,tdm,2), c2(source10,1,tdm,0);
AudioConnection c3(source10,2,tdm,6), c4(source10,3,tdm,4);
AudioConnection c5(source10,4,tdm,10), c6(source10,5,tdm,8);
AudioConnection c7(source10,6,phonesL,0), c8(source10,7,phonesR,0);
AudioConnection c9(phonesL,0,tdm,14), c10(phonesR,0,tdm,12);
File wav;
const char *const names10[]={"READY","PLAYING","PAUSED","END","ERROR"};
bool hardwareOK=false,repeat10=false,terminalReported=false;
uint32_t runs=0,badRuns=0;
float phones=0;
uint32_t maxTx=0;
int knob=0;
constexpr int PEN_IRQ=4;
bool gateTouch=true;
unsigned touchReads=0,irqLow=0,presses=0;
int diagMode=0,rawLo=4096,rawHi=-1,rawLast=-1;
unsigned redraws=0,writes=0;
bool mutedPhones=false;
float filtered=-1,anchor=-1;

enum Request {NONE11,STOP11,RESTART11};
Request pending=NONE11;

bool freshPanel=true,mixPage=false,dirty13=true,refresh13=true;

void drawBase();
void drawUI();
void transport(int action);
void halt10();
void apply13();
static uint16_t screen[320][480];
int page14=0,offset14=0,browse14=-1;
bool paint14=true;
int nextList14=-1,nextPos14=0;
bool switching14=false;
int tab15=1,row15=0,bus15=0;
bool edit15=false;
#ifdef BTRACK_USB
static bool sdReady=false, codecReady=false, usbActive=false, discardUsb=false;
static bool waitRelease=false;
#include "UsbSession.h"
#define PLAYER_VERSION "BT17C"
#else
#define PLAYER_VERSION "BT15B"
#endif
void player14(){
  edit15=false;
  page14=0;mixPage=false;refresh13=paint14=true;
}
void select14(int list,int pos){
  halt10();
  list14=list;index14=pos;current14=resolve14(list,pos);
  Song14 &t=songs[current14];
  memcpy(routes14,t.route,16);
  restore14();set13(build13(),true);frames=t.length;
  repeat10=t.loop;
  for(auto &c:clips13)c=0;
  freshPanel=refresh13=paint14=true;
#ifdef BTRACK_USB
  if(usbActive)return;
#endif
  Serial.printf("SELECT %s %s %uCH\n",t.id,t.title,t.ch);
}
void request14(int l,int p){
  if(!hardwareOK||switching14||pending!=NONE11||p<0||p>=size14(l))return;
  nextList14=l;nextPos14=p;switching14=true;transport(2);
  player14();
}
void commit14(){
  if(!switching14)return;
  switching14=false;
  if(!save14()){paint14=true;return;}
  if(nextList14!=list14)auto14=nextList14>=0&&lists[nextList14].advance;
  select14(nextList14,nextPos14);
}
void edited14(){
  apply13();changed14=true;lastEdit14=millis();writeError14=false;
}
int count14(){return page14==1?ns:page14==2?nl:size14(browse14);}
void browsePage14(int page){
  mixPage=false;page14=page;offset14=0;paint14=true;
  if(page==1&&current14>=0)offset14=current14/4*4;
  if(page==3&&browse14==list14)offset14=index14/4*4;
  row15=offset14;
  if(page==1&&current14>=0)row15=current14;
  if(page==3&&browse14==list14)row15=index14;
  if(page==2&&list14>=0){row15=list14;offset14=row15/4*4;}
}
void navAction14(int k){
  if(k==30)player14();
  if(k==31)browsePage14(1);
  if(k==32)browsePage14(2);
  if(k==33){edit15=false;page14=0;mixPage=true;freshPanel=true;}
  if(k==34||k==35)request14(list14,index14+(k==34?-1:1));
  if(k==36){auto14=!auto14;paint14=true;}
  if(k==37){repeat10=!repeat10;paint14=true;}
  if(k==38&&offset14>=4){offset14-=4;row15=offset14;paint14=true;}
  if(k==39&&offset14+4<count14()){offset14+=4;row15=offset14;paint14=true;}
  if(k>=40&&k<44){
    int n=offset14+k-40;
    if(n>=count14())return;
    if(page14==2){browse14=n;browsePage14(3);}
    else request14(page14==1?-1:browse14,n);
  }
  if(k==44&&list14>=0){browse14=list14;browsePage14(3);}
}
void report10(){
  if(!Serial)return;
#ifdef BTRACK_USB
  if(discardUsb)return;
  Usb17::advertise();
#endif
  AudioNoInterrupts();
  uint32_t r=consumed,avail=published-r,lo=lowFrames,under=underruns,allocFail=poolErrors;
  RunMode state=runState;
  AudioInterrupts();
  Serial.printf("LIB tracks=%d playlists=%d skipped=%d id=%s list=%d item=%d auto=%d dirty=%d saveError=%d\n",ns,nl,skips,current14>=0?songs[current14].id:"-",list14+1,index14+1,auto14,changed14,writeError14);
  Serial.printf(PLAYER_VERSION " %s %s run=%lu bad=%lu repeat=%d frames=%lu/%lu buf=%lu min=%lu readMaxUs=%lu reads=%lu underrun=%lu poolFail=%lu cpu=%.2f peak=%.2f blocksMax=%u lcdMaxUs=%lu phones=%d%%\n",
    names10[state],fault,(unsigned long)runs,(unsigned long)badRuns,int(repeat10),
    (unsigned long)r,(unsigned long)frames,(unsigned long)avail,(unsigned long)lo,
    (unsigned long)worstRead,(unsigned long)readCount,(unsigned long)under,(unsigned long)allocFail,
    AudioProcessorUsage(),AudioProcessorUsageMax(),unsigned(AudioMemoryUsageMax()),(unsigned long)maxTx,knob);
  Serial.printf("MIX links=%d%d%d clips=",paired[0],paired[1],paired[2]);
  for(int i=0;i<8;i++)Serial.printf("%lu%s",(unsigned long)clips13[i],i==7?"\n":",");
  Serial.printf("TOUCH gate=%d irq=%d low=%u touchReads=%u presses=%u\n",
    int(gateTouch),digitalRead(PEN_IRQ),irqLow,touchReads,presses);
  touchReads=irqLow=presses=0;
  Serial.printf("DIAG mode=%d mute=%d gain=%.5f raw=%d range=%d..%d writes=%u digits=%u\n",
    diagMode,int(mutedPhones),mutedPhones?0.0:double(phones),rawLast,rawHi<0?-1:rawLo,rawHi,writes,redraws);
  rawLo=4096;rawHi=-1;writes=redraws=0;
}
void halt10(){
  AudioNoInterrupts();
  runState=READY;ramp=0;fadingOut=false;
  for(auto &p:peaks)p=0;
  AudioInterrupts();
  if(wav)wav.close();
  consumed=0;published=0;frames=0;
  terminalReported=false;fault="";
}
void play10(){
  halt10();
  for(auto &c:clips13)c=0;
  set13(build13(),true);
  runs++;maxTx=0;lowFrames=CAP;underruns=0;poolErrors=0;worstRead=0;readCount=0;
  AudioProcessorUsageMaxReset();AudioMemoryUsageMaxReset();
  char audio[96];path14(audio,songs[current14].id,"audio.wav");wav=SD.open(audio,FILE_READ);
  const char* err=wav?parseWave(wav):"OPEN WAV";
  if(!err&&(frames!=songs[current14].length||wavChannels!=songs[current14].ch))err="WAV CHANGED";
  if(err){fault=err;runState=FAILED;return;}
  while(refill(wav)){}
  if(runState==FAILED)return;
  fencePCM();runState=PLAYING;

}
XPT2046_Touchscreen touch(5);
constexpr int SEL=10, RS=9, RST=6;
const SPISettings lcd(24000000,MSBFIRST,SPI_MODE0);
const uint16_t bg=0x0863,card=0x1926,white=0xF7DF,muted=0x94F5,
  mint=0x3F57,blue=0x453F,amber=0xFDC6,red=0xFB2B;
int leftEdge[320],rightEdge[320];

void sendWord(uint16_t w){SPI.transfer(uint8_t(w>>8));SPI.transfer(uint8_t(w));}
void cmdLCD(uint8_t c){digitalWrite(RS,LOW);sendWord(c);digitalWrite(RS,HIGH);}
void startLCD(){SPI.beginTransaction(lcd);digitalWrite(SEL,LOW);}
void endLCD(){digitalWrite(SEL,HIGH);SPI.endTransaction();}
void lcdInit(){
  for(int pin : {5,SEL,RS,RST}) {pinMode(pin,OUTPUT);digitalWrite(pin,HIGH);}
  pinMode(PEN_IRQ,INPUT_PULLUP);
  SPI.begin();
  digitalWrite(RST,LOW);delay(25);digitalWrite(RST,HIGH);delay(200);
  startLCD();cmdLCD(0x11);endLCD();delay(150);
  startLCD();cmdLCD(0x3A);sendWord(0x55);cmdLCD(0x36);sendWord(0xE8);
  cmdLCD(0x13);cmdLCD(0x29);endLCD();delay(100);
  touch.begin();touch.setRotation(1);
  // One initial conversion leaves the controller in PENIRQ-enabled power down.
  delay(5);touch.getPoint();
}
void addrLCD(int a,int b){
  sendWord(a>>8);sendWord(a&255);sendWord(b>>8);sendWord(b&255);
}
// At most 240 pixels per SPI transaction. Release the bus between chunks.
void flushRow(){
  static int row=0;
  for(int count=0;count<320;count++){
    int y=row;row=(row+1)%320;
    int x=leftEdge[y],end=min(rightEdge[y],x+240);
    if(end<=x)continue;
    uint32_t t=micros();
    startLCD();cmdLCD(0x2A);addrLCD(x,end-1);cmdLCD(0x2B);addrLCD(y,y);
    cmdLCD(0x2C);
    for(int col=x;col<end;col++)sendWord(screen[y][col]);
    endLCD();
    uint32_t dt=micros()-t;if(dt>maxTx)maxTx=dt;
    leftEdge[y]=end;
    if(end==rightEdge[y]){leftEdge[y]=480;rightEdge[y]=0;}
    return;
  }
}
void rect(int x,int y,int w,int h,uint16_t color){
  if(x<0||y<0||w<=0||h<=0||x+w>480||y+h>320)return;
  for(int j=y;j<y+h;j++){
    leftEdge[j]=min(leftEdge[j],x);rightEdge[j]=max(rightEdge[j],x+w);
    for(int i=x;i<x+w;i++)screen[j][i]=color;
  }
}
// 5x7 uppercase glyphs, top row first
const char alphabet[]="0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ.:%/-";
const uint8_t font09[][7]={
{14,17,17,17,17,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},
{30,1,1,14,1,1,30},{2,6,10,18,31,2,2},{31,16,16,30,1,1,30},
{14,16,16,30,17,17,14},{31,1,2,4,8,8,8},{14,17,17,14,17,17,14},
{14,17,17,15,1,1,14},{14,17,17,31,17,17,17},{30,17,17,30,17,17,30},
{15,16,16,16,16,16,15},{30,17,17,17,17,17,30},{31,16,16,30,16,16,31},
{31,16,16,30,16,16,16},{15,16,16,23,17,17,15},{17,17,17,31,17,17,17},
{14,4,4,4,4,4,14},{7,2,2,2,2,18,12},{17,18,20,24,20,18,17},
{16,16,16,16,16,16,31},{17,27,21,21,17,17,17},{17,25,25,21,19,19,17},
{14,17,17,17,17,17,14},{30,17,17,30,16,16,16},{14,17,17,17,21,18,13},
{30,17,17,30,20,18,17},{15,16,16,14,1,1,30},{31,4,4,4,4,4,4},
{17,17,17,17,17,17,14},{17,17,17,17,17,10,4},{17,17,17,21,21,21,10},
{17,17,10,4,10,17,17},{17,17,10,4,4,4,4},{31,1,2,4,8,16,31},
{0,0,0,0,0,6,6},{0,4,4,0,4,4,0},{25,26,2,4,8,11,19},
{1,1,2,4,8,16,16},{0,0,0,31,0,0,0}};
static const uint8_t ru14[][7]={
{14,17,17,31,17,17,17},{31,16,16,30,17,17,30},{30,17,17,30,17,17,30},{31,16,16,16,16,16,16},
{6,10,10,10,10,31,17},{31,16,16,30,16,16,31},{21,21,21,14,21,21,21},{14,17,1,6,1,17,14},
{17,17,19,21,25,17,17},{10,4,17,19,21,25,17},{17,18,20,24,20,18,17},{7,9,9,9,9,9,17},
{17,27,21,21,17,17,17},{17,17,17,31,17,17,17},{14,17,17,17,17,17,14},{31,17,17,17,17,17,17},
{30,17,17,30,16,16,16},{14,17,16,16,16,17,14},{31,4,4,4,4,4,4},{17,17,17,15,1,17,14},
{4,14,21,21,21,14,4},{17,17,10,4,10,17,17},{18,18,18,18,18,31,1},{17,17,17,15,1,1,1},
{21,21,21,21,21,21,31},{21,21,21,21,21,31,1},{24,8,8,14,9,9,14},{17,17,17,25,21,21,25},
{16,16,16,30,17,17,30},{14,17,1,7,1,17,14},{18,21,21,29,21,21,18},{15,17,17,15,5,9,17}
};
void label(int x,int y,const char* s,int scale,uint16_t color){
  for(;*s;s++,x+=6*scale){
    if(*s=='+'){rect(x,y+3*scale,5*scale,scale,color);rect(x+2*scale,y+scale,scale,5*scale,color);continue;}
    const uint8_t *glyph=nullptr;
    unsigned char a=*s;
    if(a>=128){
      if((a==208||a==209)&&s[1]){
        int cp=((a&31)<<6)|(s[1]&63);++s;
        if(cp==1025||cp==1105)cp=1045;
        if(cp>=1040&&cp<=1103)glyph=ru14[(cp-1040)%32];
      }else while((s[1]&0xc0)==0x80)++s;
    }else{
      const char* m=strchr(alphabet,toupper(a));if(m)glyph=font09[m-alphabet];
    }
    if(!glyph)continue;
    for(int r=0;r<7;r++)for(int c=0;c<5;c++)
      if(glyph[r]&(16>>c))rect(x+c*scale,y+r*scale,scale,scale,color);
  }
}
void transport(int action){
  if(!hardwareOK||pending!=NONE11)return;
  AudioNoInterrupts();
  bool start=false;
  if(action==0){
    if(runState==PAUSED || runState==PLAYING){
      fadingOut=false;runState=PLAYING;
    }else start=true;
  }else if(action==1){
    if(runState==PLAYING)fadingOut=true;
  }else{
    pending=action==2?STOP11:RESTART11;
    if(action==2){repeat10=false;paint14=true;}
    if(runState==PLAYING)fadingOut=true;
  }
  AudioInterrupts();
  if(start)play10();
}
void apply13(){
  Matrix13 mix=build13();
  AudioNoInterrupts();
  set13(mix,runState!=PLAYING);
  AudioInterrupts();
  dirty13=true;
}
void button13(int x,int y,int w,const char *t,uint16_t c){
  rect(x,y,w,42,c);
  label(x+(w-int(strlen(t))*12+2)/2,y+14,t,2,c==card?white:bg);
}
void rail13(int i,int top,int bottom){
  int x=4+68*i;
  rect(x+2,top,44,bottom-top+1,bg);
  for(int j=0;j<=12;j++){
    int y=106+12*j;
    if(y>=top && y<=bottom){
      int len=j%3?5:10;
      rect(x+5,y,len,1,muted);rect(x+43-len,y,len,1,muted);
    }
  }
  rect(x+22,top,4,bottom-top+1,card);
}
void cap13(int i){
  int x=4+68*i,y=106+atten[i];
  rect(x+4,y-11,40,23,0x0000);
  rect(x+5,y-10,38,19,0x6B91);
  rect(x+5,y-10,38,5,white);
  rect(x+5,y-5,38,4,0xBDF7);
  rect(x+5,y-1,38,3,mutedOut[i]?red:i==6?blue:mint);
  rect(x+5,y+2,38,2,bg);
}
void mixerUI13(const uint32_t *level,int state){
  static int last[7],wasMuted[7],vu[8],lastPair[3],status;
  if(freshPanel){
    rect(0,0,480,320,bg);
    button13(5,4,78,"BACK",card);
    for(int k=0;k<3;k++)lastPair[k]=-1;
    status=-1;
    for(int i=0;i<7;i++){
      int x=4+68*i;
      if(i)rect(x-2,55,1,206,i%2?card:muted);
      char title[]="OUT1";title[3]+=i;
      label(x+(i==6?21:9),56,i==6?"PH":title,2,i==6?blue:mint);
      rail13(i,94,262);last[i]=-1;wasMuted[i]=-1;
    }
    for(int i=0;i<8;i++)vu[i]=-1;
    freshPanel=false;
  }
  for(int k=0;k<3;k++){
    if(lastPair[k]!=int(paired[k])){
      const char *names[]={"1/2","3/4","5/6"};
      button13(89+97*k,4,91,names[k],paired[k]?mint:card);
      lastPair[k]=paired[k];
    }
  }
  if(status!=state){
    button13(380,4,95,state==PLAYING?"PAUSE":state==FAILED?"ERROR":"PLAY",state==FAILED?red:state==PLAYING?amber:mint);
    status=state;
  }
  for(int i=0;i<7;i++){
    int x=4+68*i;
    rect(x+4,50,56,4,i==bus15?(edit15?red:amber):bg);
    if(last[i]!=atten[i]||wasMuted[i]!=int(mutedOut[i])){
      if(last[i]>=0)rail13(i,95+last[i],117+last[i]);
      cap13(i);
      rect(x+2,74,60,16,bg);
      char b[20];
      int db=db13(atten[i]);
      if(atten[i]==144)strcpy(b,"OFF");
      else snprintf(b,sizeof b,"%d",db);
      if(atten[i]==144)label(x+15,75,b,2,white);
      else{
        label(x+39-int(strlen(b))*12,75,b,2,white);
        label(x+42,81,"DB",1,muted);
      }
      if(wasMuted[i]!=int(mutedOut[i]))button13(x+1,272,62,"MUTE",mutedOut[i]?red:card);
      last[i]=atten[i];wasMuted[i]=mutedOut[i];
    }
  }
  for(int i=0;i<8;i++){
    int x=4+68*min(i,6)+(i==7?57:48);
    int val=level[i]?max(0,int(ceilf(24+10.f*log10f(level[i]/32768.f)))):0;
    val=max(val,vu[i]-3);
    for(int j=0;j<24;j++)if(vu[i]<0||((j<vu[i])!=(j<val)))
      rect(x,248-6*j,i<6?10:6,5,j>=val?card:j>=23?red:j>=20?amber:i<6?mint:blue);
    vu[i]=val;
  }
}
int hit13(int x,int y){
  if(x<0||x>=480||y<0||y>=320)return -1;
  if(!mixPage){
    if(y<48)return 30+x/120;
    if(page14){
      if(y>=79&&y<271)return 40+(y-79)/48;
      if(y>=274)return x<150?38:x>=330?39:page14==3?32:30;
      return -1;
    }
    if(y>=96&&y<126&&x<330)return 44;
    if(y>=206&&y<255)return 34+x/120;
    if(y>=261)return x/160;
    return -1;
  }
  if(y<49){
    if(x<85)return 4;
    if(x>=380)return 5;
    if(x>=89&&x<380)return 6+(x-89)/97;
  }
  if(x<4)return -1;
  int i=(x-4)/68;
  if(y>=270)return 10+i;
  if(y>=90&&y<=265&&abs(y-106-atten[i])<=18)return 20+i;
  return -1;
}
void action13(int key){
  if(!hardwareOK&&key==33)return;
  if(key>=30){navAction14(key);return;}
  if(key<3){transport(key);return;}
  if(key==3){mixPage=true;freshPanel=true;drawUI();return;}
  if(key==4){player14();drawUI();return;}
  if(key==5){transport(runState==PLAYING?1:0);return;}
  if(key>=6&&key<=8){
    int p=key-6,a=p*2;
    paired[p]=!paired[p];
    if(paired[p]){
      atten[a]=atten[a+1]=max(atten[a],atten[a+1]);
      mutedOut[a]=mutedOut[a+1]=mutedOut[a]||mutedOut[a+1];
    }
  }else if(key>=10&&key<=16){
    int i=key-10;
    mutedOut[i]=!mutedOut[i];
    if(i<6&&paired[i/2])mutedOut[i^1]=mutedOut[i];
  }else return;
  edited14();
}
void drag13(int i,int value){
  int a=constrain(value,0,144);
  if(a<3)a=0;
  if(a>141)a=144;
  if(a==atten[i]||(a>0&&a<144&&abs(a-atten[i])<3))return;
  atten[i]=a;
  if(i<6&&paired[i/2])atten[i^1]=a;
  edited14();
}
void readPanel(){
  static int prev=-1,hits=0,up=0,drag=-1,offset=0;
  static bool latched=false;
  bool down=digitalRead(PEN_IRQ)==LOW;
  if(down)++irqLow;
  int x=0,y=0;
  bool valid=false;
  if(!gateTouch||down){
    if(gateTouch&&latched&&drag<0){up=0;return;}
    ++touchReads;
    TS_Point p=touch.getPoint();
    if(p.z>=300){
      float u=p.x-2114.75f,v=p.y-2062.50f;
      x=lroundf(240+0.129994f*u+0.000047f*v);
      y=lroundf(160+0.000018f*u-0.087397f*v);
      valid=true;
    }
  }
  if(!valid){
    prev=-1;hits=0;
    if(++up>=4){up=4;latched=false;drag=-1;}
    return;
  }
  up=0;
  if(latched){
    if(drag>=0&&abs(x-(28+68*drag))<65)drag13(drag,y-offset);
    return;
  }
  int key=hit13(x,y);
  if(key!=prev){hits=0;prev=key;}
  if(key>=0&&++hits>=2){
    latched=true;++presses;
    if(key>=20&&key<=26){drag=key-20;bus15=drag;edit15=false;offset=y-atten[drag];}
    else action13(key);
  }
}
void setPhones(float g){
  AudioNoInterrupts();
  phonesL.gain(g);phonesR.gain(g);
  AudioInterrupts();
  ++writes;
}
// 0: filtered. 1: original. 2..6: retain last gain.
// 3 freezes digits, 4 stops LCD transfers, 5 stops touch, 6 stops A2.
void readKnob(){
  if(diagMode==6)return;
  int raw=analogRead(A2);
  rawLast=raw;
  if(raw<rawLo)rawLo=raw;
  if(raw>rawHi)rawHi=raw;
  if(diagMode>=3)return;
  float k=raw/4095.0f;
  if(diagMode==0){
    if(filtered<0)filtered=raw;
    filtered+=0.12f*(raw-filtered);
    // A2 at the mechanical minimum measured 1..69 on this unit.
    if(filtered<=48 || (anchor==0 && filtered<75))anchor=0;
    else if(filtered>4080)anchor=4095;
    else if(anchor<0 || fabsf(filtered-anchor)>=36)anchor=filtered;
    k=anchor/4095.0f;
  }
  knob=lroundf(100*k);
  if(diagMode==2)return;
  float target=(diagMode==0?anchor:float(raw))<30?0.0f:k*k;
  float next=phones+0.15f*(target-phones);
  if(diagMode==0 && fabsf(next-target)<0.00002f)next=target;
  if(next<0.0001f)next=0;
  if(!mutedPhones && (diagMode==1||next!=phones))setPhones(next);
  phones=next;
}
void commandDiag(int key){
  if(key=='m'){
    mutedPhones=true;setPhones(0);
  }else if(key=='u'){
    if(diagMode>=2){Serial.println("Select 0 or 1 before unmute");return;}
    phones=0;mutedPhones=false;
  }else{
    diagMode=key-'0';
    if(diagMode==0)filtered=anchor=-1;
    if(diagMode==6)rawLast=-1;
  }
  rawHi=-1;rawLo=4096;writes=redraws=0;
  Serial.printf("DIAG mode=%d mute=%d\n",diagMode,int(mutedPhones));
}
void nav14(){
  const char* tabs[]={"PLAYER","LIBRARY","PLAYLISTS","MIXER"};
  for(int i=0;i<4;i++)button13(3+i*120,3,114,tabs[i],i==(page14==3?2:page14)?mint:card);
  if(!page14)rect(5+120*tab15,45,110,4,amber);
}
void clock14(char *p,uint32_t n){
  n/=RATE;snprintf(p,20,"%02lu:%02lu",(unsigned long)(n/60),(unsigned long)(n%60));
}
void short14(int x,int y,const char *s,int chars,int scale,uint16_t c){
  char b[96];int i=0;
  while(*s&&chars-->0&&i<90){
    b[i++]=*s++;
    while((*s&0xC0)==0x80&&i<90)b[i++]=*s++;
  }
  b[i]=0;label(x,y,b,scale,c);
}
void drawList14(){
  rect(0,0,480,320,bg);nav14();
  char b[60],clock[20];
  int count=count14();
  short14(10,55,page14==1?"LIBRARY":page14==2?"PLAYLISTS":lists[browse14].title,26,2,mint);
  snprintf(b,sizeof b,"%d/%d",count?offset14/4+1:0,(count+3)/4);
  label(366,55,b,2,muted);
  if(!count)label(20,105,"EMPTY",3,muted);
  for(int i=0;i<4&&i+offset14<count;i++){
    int n=i+offset14,y=79+i*48;
    bool chosen=page14==2?n==list14:page14==1?n==current14:browse14==list14&&index14==n;
    rect(5,y,470,45,card);
    if(n==row15)rect(466,y,9,45,amber);
    if(chosen)rect(5,y,4,45,mint);
    snprintf(b,sizeof b,"%02d",n+1);label(13,y+15,b,2,muted);
    if(page14==2){
      List14 &l=lists[n];short14(56,y+6,l.title,33,2,white);
      snprintf(b,sizeof b,"%d TRACKS / %s",l.count,l.advance?"AUTO":"MANUAL");
      label(56,y+25,b,2,muted);
    }else{
      Song14 &t=songs[page14==1?n:lists[browse14].ref[n]];
      short14(56,y+6,t.title,26,2,white);short14(56,y+25,t.artist,26,2,muted);
      clock14(clock,t.length);label(379,y+6,clock,2,mint);
      snprintf(b,sizeof b,"%d CH",t.ch);label(379,y+25,b,2,muted);
    }
  }
  button13(5,275,142,"UP",card);button13(333,275,142,"DOWN",card);
  button13(154,275,172,page14==3?"ALL LISTS":"PLAYER",card);
}
void drawBase(){
  rect(0,0,480,320,bg);nav14();
  if(current14>=0){
    Song14 &t=songs[current14];
    short14(10,54,t.title,18,3,white);
    short14(10,82,t.artist,21,2,muted);
    char b[60],clock[20];clock14(clock,t.length);
    snprintf(b,sizeof b,"%uCH %s",t.ch,clock);label(328,82,b,2,muted);
    snprintf(b,sizeof b,"%d/%d",index14+1,size14(list14));
    label(10,105,b,2,blue);
    short14(112,105,list14<0?"LIBRARY":lists[list14].title,18,2,blue);
  }
  const char *names[]={"1/2","3/4","5/6","PH"};
  for(int i=0;i<4;i++){
    int x=9+i*118;
    label(x,152,names[i],2,i==3?blue:muted);
    for(int j=0;j<2;j++)for(int k=0;k<14;k++)rect(x+40+5*k,149+11*j,4,8,card);
  }
  button13(4,209,111,"PREV",card);button13(124,209,111,"NEXT",card);
  button13(244,209,111,auto14?"AUTO":"MANUAL",auto14?mint:card);
  button13(364,209,111,"REPEAT",repeat10?amber:card);
  for(int i=0;i<3;i++)button13(4+160*i,265,151,i==0?"PLAY":i==1?"PAUSE":"STOP",card);
}
void drawUI(){
  static int bars[8],lastSec=-1,lastState=-1,lastBuf=-1,lastKnob=-1,lastFlags=-1,lastPos=-1;
  uint32_t lev[8];
  AudioNoInterrupts();
  for(int i=0;i<8;i++){lev[i]=peaks[i];peaks[i]=0;}
  uint32_t pos=consumed,buf=published-pos;int state=runState;
  AudioInterrupts();
  if(mixPage){mixerUI13(lev,state);return;}
  if(page14){if(paint14)drawList14();paint14=false;return;}
  if(paint14){
    drawBase();paint14=false;memset(bars,0,sizeof bars);
    lastSec=lastState=lastBuf=lastKnob=lastFlags=lastPos=-1;
  }
  char b[48];
  if(int(pos/RATE)!=lastSec){
    lastSec=pos/RATE;rect(340,51,140,26,bg);clock14(b,pos);label(342,52,b,3,mint);
  }
  bool clip=false;for(auto &c:clips13)clip|=c!=0;
  int flags=writeError14?5:poolErrors||underruns?4:clip?3:changed14?2:skips?1:0;
  if(lastState!=state||flags!=lastFlags){
    lastFlags=flags;lastState=state;
    rect(330,103,150,18,bg);label(338,105,names10[state],2,state==PLAYING?mint:amber);
    rect(142,178,180,21,bg);
    const char *msg[]={PLAYER_VERSION,"SKIPPED","UNSAVED","CLIP","DROP","SAVE ERROR"};
    short14(148,182,state==FAILED?fault:msg[flags],14,2,state==FAILED||flags>=3?red:flags?amber:muted);
    for(int i=0;i<3;i++)rect(4+160*i,306,151,5,(i==0&&state==PLAYING)||(i==1&&state==PAUSED)?mint:card);
  }
  int p=frames?uint64_t(pos)*460/frames:0;
  if(p!=lastPos){lastPos=p;rect(10,130,p,5,mint);rect(10+p,130,460-p,5,card);}
  for(int i=0;i<8;i++){
    int v=lev[i]?max(0,int(ceilf(14+5*log10f(lev[i]/32768.f)))):0;
    v=max(v,bars[i]-2);
    for(int k=min(v,bars[i]);k<max(v,bars[i]);k++)
      rect(49+118*(i/2)+5*k,149+11*(i%2),4,8,k>=v?card:k>=13?red:k>=11?amber:i>=6?blue:mint);
    bars[i]=v;
  }
  int w=buf*80/CAP;
  if(lastBuf!=w){lastBuf=w;label(10,182,"BUF",2,muted);rect(52,182,w,13,blue);rect(52+w,182,80-w,13,card);}
  if(lastKnob!=knob){lastKnob=knob;rect(326,179,154,20,bg);snprintf(b,sizeof b,"PHONES %3d%%",knob);label(330,182,b,2,white);}
}
#include "Controls15.h"
#ifdef BTRACK_USB
#include "UsbMode.h"
#endif
void setup(){
  Serial.begin(115200);
  analogReadResolution(12);analogReadAveraging(16);
  AudioMemory(96);phonesL.gain(0);phonesR.gain(0);
  delay(1500);
#ifdef BTRACK_USB
  Serial.setTimeout(1000);
  Usb17::initCRC();
  codecReady=codec.enable();
  if(codecReady){delay(200);codec.volume(0.2f);}
  sdReady=SD.begin(BUILTIN_SDCARD);
  Usb17::reload();
#else
  if(!codec.enable())fault="CODEC";
  else{
    delay(200);codec.volume(0.2f);
    if(!SD.begin(BUILTIN_SDCARD))fault="SD_INIT";
    else hardwareOK=true;
  }
  if(hardwareOK){
    scan14();
    if(ns)select14(-1,index14);
    else {hardwareOK=false;fault="NO TRACKS";}
  }
  if(!hardwareOK)runState=FAILED;
#endif
  lcdInit();drawBase();readKnob();drawUI();
  for(int i=0;i<640;i++)flushRow();
  maxTx=0;
  Panel15::begin();
}
void loop(){
  static elapsedMillis potTick,touchTick,uiTick,statsTick;
  if(runState==PLAYING||runState==PAUSED)refill(wav);
  if(hardwareOK && (runState==ENDED||runState==FAILED)&&!terminalReported){
    terminalReported=true;
    if(wav)wav.close();
    if(underruns||poolErrors||runState==FAILED)badRuns++;
    if(runState==FAILED){repeat10=false;pending=NONE11;switching14=false;paint14=true;}
    report10();
    if(runState==ENDED&&pending==NONE11&&save14()){
      if(repeat10)play10();
      else if(auto14&&index14+1<size14(list14)){
        select14(list14,index14+1);play10();
      }
    }
  }
  if(pending!=NONE11&&runState!=PLAYING){
    if(pending==STOP11){
      halt10();frames=songs[current14].length;paint14=true;
      if(switching14)commit14();else save14();
    }else play10();
    pending=NONE11;
  }
  if(changed14&&!writeError14&&runState!=PLAYING&&millis()-lastEdit14>1200)save14();
#ifdef BTRACK_USB
  if(waitRelease)Usb17::releasePanel();
  else
#endif
  if(hardwareOK)Panel15::poll();
  if(potTick>=5){potTick=0;readKnob();}
#ifdef BTRACK_USB
  if(!waitRelease)
#endif
  if(touchTick>=12){touchTick=0;if(diagMode<5)readPanel();}
  if(uiTick>=(mixPage?35:65)){uiTick=0;drawUI();}
  if(statsTick>=1000){statsTick=0;report10();}
#ifdef BTRACK_USB
  if(discardUsb){
    Serial.clear();
    if(!Serial)discardUsb=false;
  }else
#endif
  if(Serial.available()){
    int key=Serial.read();
    if((key>='0'&&key<='6')||key=='m'||key=='u')commandDiag(key);
    else switch(key){
#ifdef BTRACK_USB
      case 'U':Usb17::run();break;
#endif
      case 'v':
        for(int i=0;i<7;i++)Serial.printf("BUS %d dB=%d off=%d mute=%d\n",i+1,db13(atten[i]),atten[i]==144,mutedOut[i]);
        break;
      case 'z':if(current14>=0){defaults13();edited14();}break;
      case 'n':navAction14(35);break;
      case 'b':navAction14(34);break;
      case 'g':navAction14(36);break;
      case 't':
        gateTouch=!gateTouch;
        Serial.printf("MIX links=%d%d%d clips=",paired[0],paired[1],paired[2]);
  for(int i=0;i<8;i++)Serial.printf("%lu%s",(unsigned long)clips13[i],i==7?"\n":",");
  Serial.printf("TOUCH gate=%d\n",int(gateTouch));
        break;
      case 'p':transport(0);break;
      case 'a':transport(1);break;
      case 's':transport(2);break;
      case 'r':transport(3);break;
      case 'l':navAction14(37);break;
      case '?':Serial.printf("ENC invalid=%u\n",Panel15::invalid);report10();break;
    }
  }
  if(diagMode<4)flushRow();
}
