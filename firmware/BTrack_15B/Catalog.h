#pragma once
#include <stdlib.h>
#include <ctype.h>
// Bounded JSON subset: UTF-8 strings, arrays, objects, bool and unsigned integers.
struct Token14 {char *s;int next;char type;};
DMAMEM static char json14[8194];
DMAMEM static Token14 tokens14[480];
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
static bool load14(File &f){
  if(!f||!f.size()||f.size()>8192)return false;
  size_t n=f.size();if(f.read(json14,n)!=n||memchr(json14,0,n))return false;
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
static bool flag14(const char *key,bool def=false){
  int i=field14(key);return i<0?def:tokens14[i].type=='t';
}
struct Song14{
  char id[5],title[81],artist[65];
  uint32_t length;
  uint8_t ch,route[16];
  bool loop;
};
struct List14{
  char title[81];int count;bool advance;uint8_t ref[128];
};
DMAMEM static Song14 songs[256];
DMAMEM static List14 lists[24];
static int ns=0,nl=0,skips=0,current14=-1,list14=-1,index14=0;
static bool auto14=false;
static void path14(char *p,const char *id,const char *file){
  snprintf(p,96,"/BTRACK/library/%.4s/%s",id,file);
}
static int lookup14(const char *id){
  for(int i=0;i<ns;i++)if(!strcmp(songs[i].id,id))return i;
  return -1;
}
static bool song14(const char *id){
  if(ns>=256||strlen(id)!=4||strspn(id,"0123456789")!=4||lookup14(id)>=0)return false;
  char path[96];path14(path,id,"track.json");File f=SD.open(path);
  if(!load14(f)||strcmp(txt14("id"),id)||!*txt14("title"))return false;
  f.close();
  Song14 &s=songs[ns];s=Song14{};
  strcpy(s.id,id);
  if(strlen(txt14("title"))>=sizeof s.title||strlen(txt14("artist"))>=sizeof s.artist)return false;
  strcpy(s.title,txt14("title"));strcpy(s.artist,txt14("artist"));s.loop=flag14("repeat");
  path14(path,id,"audio.wav");f=SD.open(path);
  if(!f||parseWave(f))return false;
  s.length=frames;s.ch=wavChannels;
  int a=field14("routes");
  if(a<0){
    for(int k=0;k<s.ch;k++)s.route[k]=s.ch==1?195:s.ch==2?(k?130:65):1<<(k%8);
  }else{
    if(tokens14[a].type!='['||tokens14[a].next!=a+1+s.ch)return false;
    for(int k=0;k<s.ch;k++){
      Token14 &t=tokens14[a+1+k];if(t.type!='n'||atoi(t.s)>255)return false;
      s.route[k]=atoi(t.s);
    }
  }
  ++ns;return true;
}
static bool playlist14(File &f){
  if(nl>=24||!load14(f)||!*txt14("title")||strlen(txt14("title"))>80)return false;
  List14 &l=lists[nl];l=List14{};
  strcpy(l.title,txt14("title"));l.advance=flag14("auto");
  int a=field14("tracks");
  if(a<0||tokens14[a].type!='[')return false;
  for(int k=a+1;k<tokens14[a].next;k++){
    if(tokens14[k].type!='"'||l.count>=128)return false;
    int n=lookup14(tokens14[k].s);if(n<0)return false;
    l.ref[l.count++]=n;
  }
  if(!l.count)return false;
  ++nl;return true;
}
static void scan14(bool reportSkips=true){
  File dir=SD.open("/BTRACK/library");
  if(dir)for(;;){
    File child=dir.openNextFile();if(!child)break;
    if(child.isDirectory()&&child.name()[0]!='.'){
      char id[12];snprintf(id,sizeof id,"%s",child.name());child.close();
      if(!song14(id)){skips++;if(reportSkips)Serial.printf("SKIP TRACK %s\n",id);}
    }
  }
  dir.close();frames=0;
  for(int i=1;i<ns;i++)for(int j=i;j&&strcmp(songs[j].id,songs[j-1].id)<0;j--){
    Song14 t=songs[j];songs[j]=songs[j-1];songs[j-1]=t;
  }
  dir=SD.open("/BTRACK/playlists");
  if(dir)for(;;){
    File f=dir.openNextFile();if(!f)break;
    const char *name=f.name();const char *ext=strrchr(name,'.');
    if(*name!='.'&&!f.isDirectory()&&ext&&!strcasecmp(ext,".json")&&!playlist14(f)){
      skips++;if(reportSkips)Serial.printf("SKIP LIST %s\n",name);
    }
  }
  dir.close();
  for(int i=1;i<nl;i++)for(int j=i;j&&strcmp(lists[j].title,lists[j-1].title)<0;j--){
    List14 t=lists[j];lists[j]=lists[j-1];lists[j-1]=t;
  }
  File cfg=SD.open("/BTRACK/settings.json");
  int first=load14(cfg)?lookup14(txt14("start")):-1;
  index14=ns?(first<0?0:first):-1;
}
static int size14(int list){return list<0?ns:lists[list].count;}
static int resolve14(int list,int pos){return list<0?pos:lists[list].ref[pos];}
