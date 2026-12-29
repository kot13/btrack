#pragma once
struct Record14{
  uint32_t version,seq;
  char id[5];
  uint8_t level[7],muted[7],link[3],pad[2];
  uint32_t check;
};
static_assert(sizeof(Record14)==36,"state layout");
static uint32_t checksum14(const Record14 &r){
  uint32_t h=2166136261u;
  const uint8_t *p=(const uint8_t*)&r;
  for(unsigned i=0;i<sizeof(r)-4;i++)h=(h^p[i])*16777619u;
  return h;
}
static bool changed14=false,writeError14=false;
static uint32_t seq14=0,lastEdit14=0;
static void statePath14(char *p,int slot){
  path14(p,songs[current14].id,slot?"mix1.bin":"mix0.bin");
}
static bool readRecord14(int slot,Record14 &r){
  char p[96];statePath14(p,slot);File f=SD.open(p);
  return f&&f.size()==sizeof r&&f.read(&r,sizeof r)==sizeof r&&r.version==14&&
    r.check==checksum14(r)&&!memcmp(r.id,songs[current14].id,5);
}
static void restore14(){
  defaults13();seq14=0;changed14=writeError14=false;
  for(int i=0;i<2;i++){
    Record14 r;
    if(!readRecord14(i,r)||r.seq<=seq14)continue;
    seq14=r.seq;
    for(int k=0;k<7;k++){atten[k]=r.level[k];mutedOut[k]=r.muted[k];}
    for(int k=0;k<3;k++)paired[k]=r.link[k];
  }
}
static bool save14(){
  if(!changed14||current14<0)return true;
  if(runState==PLAYING)return false;
  Record14 r={};r.version=14;r.seq=seq14+1;
  memcpy(r.id,songs[current14].id,5);
  for(int k=0;k<7;k++){r.level[k]=atten[k];r.muted[k]=mutedOut[k];}
  for(int k=0;k<3;k++)r.link[k]=paired[k];
  r.check=checksum14(r);
  char p[96];statePath14(p,r.seq&1);
  File f=SD.open(p,FILE_WRITE_BEGIN);
  if(f&&f.size()>sizeof r)f.truncate(0);
  bool ok=f&&f.write((const uint8_t*)&r,sizeof r)==sizeof r;
  if(f){f.flush();f.close();}
  Record14 test;
  ok=ok&&readRecord14(r.seq&1,test)&&!memcmp(&r,&test,sizeof r);
  writeError14=!ok;
  if(ok){changed14=false;seq14=r.seq;}
  Serial.printf("MIX %s %s\n",r.id,ok?"SAVED":"SAVE ERROR");
  return ok;
}
