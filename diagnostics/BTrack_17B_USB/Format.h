#pragma once
#include <ctype.h>

// Подмножество JSON и проверка RIFF из Catalog.h и Engine.h плеера BT15B.
// Адаптированы для FsFile без Audio, глобального состояния плеера и SD.h.
static uint16_t le16(const uint8_t *p){return p[0]|(uint16_t(p[1])<<8);}
static uint32_t le32(const uint8_t *p){return le16(p)|(uint32_t(le16(p+2))<<16);}

static const char *parseWave(FsFile &f, uint32_t &wavChannels){
  uint8_t b[40];
  if(!f.seekSet(0)||f.read(b,12)!=12||memcmp(b,"RIFF",4)||memcmp(b+8,"WAVE",4))return "RIFF";
  const uint64_t end=uint64_t(le32(b+4))+8;
  if(end>f.fileSize()||end>UINT32_MAX)return "RIFF_SIZE";
  bool formatOK=false;
  uint32_t stride = 0;
  for(uint64_t off=12;off+8<=end;){
    if(!f.seekSet(off)||f.read(b,8)!=8)return "HEADER_IO";
    const uint32_t n=le32(b+4);
    off+=8;
    if(off+n+(n&1)>end)return "TRUNCATED";
    if(!memcmp(b,"fmt ",4)){
      if(n<16||formatOK||f.read(b,n>=40?40:16)!=(n>=40?40:16))return "FMT";
      uint16_t tag=le16(b);
      if(tag==65534){
        const uint8_t guid[]={1,0,0,0,0,0,16,0,128,0,0,170,0,56,155,113};
        if(n<40||le16(b+16)<22||18u+le16(b+16)>n||le16(b+18)!=16||memcmp(b+24,guid,16))return "EXTENSIBLE";
      }else if(tag!=1)return "PCM_ONLY";
      wavChannels=le16(b+2);stride=2*wavChannels;
      if(!wavChannels||wavChannels>16||le32(b+4)!=44100u||le32(b+8)!=44100u*stride||
         le16(b+12)!=stride||le16(b+14)!=16)return "WANT PCM16 44100";
      formatOK=true;
    }else if(!memcmp(b,"data",4)){
      if(!formatOK||!n||n%stride)return "DATA";

      return nullptr; // cursor is on the first frame
    }
    off+=n+(n&1);
  }
  return "NO_DATA";
}

struct Token14 {char *s;int next;char type;};
static char json14[8194];
static Token14 tokens14[480];
static int nt14;
static char *cur14;
static char peek14(){
  while(*cur14 && isspace((unsigned char)*cur14))++cur14;
  return *cur14;
}
static int parse14(int depth){
  if(depth>6||nt14>=480)return -1;
  int i=nt14++;char c=peek14();
  Token14 &t=tokens14[i];t.s=cur14;t.type=c;
  if(c=='"'){
    char *d=++cur14;t.s=d;
    while(*cur14!='"'){
      if((unsigned char)*cur14<32)return -1;
      if(*cur14=='\\'){
        ++cur14;
        if(!*cur14||!strchr("/\\\"",*cur14))return -1;
      }
      *d++=*cur14++;
    }
    ++cur14;*d=0;
  }else if(c=='['||c=='{'){
    ++cur14;char end=c=='['?']':'}';
    if(peek14()!=end)for(;;){
      if(c=='{'){
        if(peek14()!='"'||parse14(depth+1)<0||peek14()!=':')return -1;
        ++cur14;
      }
      if(parse14(depth+1)<0)return -1;
      if(peek14()!=',')break;
      ++cur14;
    }
    if(peek14()!=end)return -1;
    ++cur14;
  }else if(isdigit((unsigned char)c)){
    do{++cur14;}while(isdigit((unsigned char)*cur14));
    if(cur14-t.s>5)return -1;
    t.type='n';
  }else if(!strncmp(cur14,"true",4))cur14+=4;
  else if(!strncmp(cur14,"false",5))cur14+=5;
  else return -1;
  t.next=nt14;
  return i;
}
static bool load14(FsFile &f){
  if(!f.isOpen()||!f.fileSize()||f.fileSize()>8192)return false;
  size_t n=f.fileSize();if(f.read(json14,n)!=int(n)||memchr(json14,0,n))return false;
  json14[n]=0;cur14=json14;nt14=0;
  return parse14(0)==0&&tokens14[0].type=='{'&&!peek14();
}
static int field14(const char *key){
  for(int j=1;j<nt14;j=tokens14[j+1].next)if(!strcmp(tokens14[j].s,key))return j+1;
  return -1;
}
static const char *txt14(const char *key){
  int i=field14(key);return i>0&&tokens14[i].type=='"'?tokens14[i].s:"";
}

static bool boolField(const char *key) {
  int i = field14(key);
  return i > 0 && (tokens14[i].type == 't' || tokens14[i].type == 'f');
}

static bool validTrack(const char *id, int channels) {
  if (strcmp(txt14("id"), id) || !*txt14("title") || strlen(txt14("title")) > 80 ||
      strlen(txt14("artist")) > 64 || !boolField("repeat")) return false;
  int i = field14("artist");
  if (i < 0 || tokens14[i].type != '"') return false;
  i = field14("routes");
  if (i < 0 || tokens14[i].type != '[' || tokens14[i].next != i + channels + 1) return false;
  for (int j = i + 1; j < tokens14[i].next; ++j)
    if (tokens14[j].type != 'n' || atoi(tokens14[j].s) > 255) return false;
  i = field14("channels");
  if (i < 0) return true;
  if (tokens14[i].type != '[' || tokens14[i].next != i + channels + 1) return false;
  for (int j = i + 1; j < tokens14[i].next; ++j)
    if (tokens14[j].type != '"') return false;
  return true;
}

static bool validPlaylist(bool (*known)(const char *)) {
  if (!*txt14("title") || strlen(txt14("title")) > 80 || !boolField("auto")) return false;
  int i = field14("tracks");
  if (i < 0 || tokens14[i].type != '[' || tokens14[i].next <= i + 1 ||
      tokens14[i].next > i + 129) return false;
  for (int j = i + 1; j < tokens14[i].next; ++j)
    if (tokens14[j].type != '"' || !known(tokens14[j].s)) return false;
  return true;
}
