#include "Mixer.h"
#pragma once
#include <stdint.h>
#include <string.h>

// One producer in loop(), one consumer in AudioStream::update().
// Counters are absolute frame indices, bounded by the RIFF size.
constexpr uint32_t CHANNELS=16, OUTPUTS=8, RATE=44100;
constexpr uint32_t CAP=8192, CHUNK=1024, BLOCK=AUDIO_BLOCK_SAMPLES;
static_assert(BLOCK==128 && CAP%CHUNK==0 && CHUNK%BLOCK==0,"ring geometry");
DMAMEM static int16_t pcm[CAP*CHANNELS] __attribute__((aligned(32)));
enum RunMode : uint8_t {READY,PLAYING,PAUSED,ENDED,FAILED};
static volatile RunMode runState=READY;
static volatile uint32_t consumed=0,published=0,lowFrames=CAP,underruns=0,poolErrors=0;
static uint32_t wavChannels=16, STRIDE=32;
static uint32_t frames=0,worstRead=0,readCount=0;
static const char* fault="";
static inline void fencePCM(){__atomic_thread_fence(__ATOMIC_SEQ_CST);}
static uint16_t le16(const uint8_t *p){return p[0]|(uint16_t(p[1])<<8);}
static uint32_t le32(const uint8_t *p){return le16(p)|(uint32_t(le16(p+2))<<16);}

static const char *parseWave(File &f){
  uint8_t b[40];
  if(!f.seek(0)||f.read(b,12)!=12||memcmp(b,"RIFF",4)||memcmp(b+8,"WAVE",4))return "RIFF";
  const uint64_t end=uint64_t(le32(b+4))+8;
  if(end>f.size()||end>UINT32_MAX)return "RIFF_SIZE";
  bool formatOK=false;
  for(uint64_t off=12;off+8<=end;){
    if(!f.seek(off)||f.read(b,8)!=8)return "HEADER_IO";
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
      wavChannels=le16(b+2);STRIDE=2*wavChannels;
      if(!wavChannels||wavChannels>16||le32(b+4)!=RATE||le32(b+8)!=RATE*STRIDE||
         le16(b+12)!=STRIDE||le16(b+14)!=16)return "WANT PCM16 44100";
      formatOK=true;
    }else if(!memcmp(b,"data",4)){
      if(!formatOK||!n||n%STRIDE)return "DATA";
      frames=n/STRIDE;
      return nullptr; // cursor is on the first frame
    }
    off+=n+(n&1);
  }
  return "NO_DATA";
}

static bool refill(File &f){
  uint32_t w=published;
  if(w>=frames)return false;
  uint32_t count=frames-w<CHUNK?frames-w:CHUNK;
  if(w-consumed+count>CAP)return false;
  fencePCM();
  uint32_t start=micros();
  int got=f.read(pcm+(w%CAP)*wavChannels,count*STRIDE);
  uint32_t dt=micros()-start;
  if(dt>worstRead)worstRead=dt;
  ++readCount;
  if(got!=int(count*STRIDE)){
    fault="SD_SHORT_READ";runState=FAILED;return false;
  }
  fencePCM();
  published=w+count;
  return true;
}

// Only update() advances the common gain. Foreground changes requests
// while the audio update interrupt is masked.
constexpr int FADE=512;
static volatile int ramp=0;
static volatile bool fadingOut=false;
static volatile uint32_t peaks[OUTPUTS]={};
class TrackSource : public AudioStream {
 public:
  TrackSource():AudioStream(0,nullptr){}
  void update() override {
    if(runState!=PLAYING)return;
    const uint32_t r=consumed,w=published;
    fencePCM();
    const uint32_t n=frames-r<BLOCK?frames-r:BLOCK;
    if(!n){runState=ENDED;return;}
    // Ignore natural drain once all samples have been read.
    if(w<frames && w-r<lowFrames)lowFrames=w-r;
    if(w-r<n){++underruns;return;} // TDM emits zeros for absent inputs; do not skip samples
    audio_block_t *out[OUTPUTS];
    for(unsigned ch=0;ch<OUTPUTS;ch++){
      out[ch]=allocate();
      if(!out[ch]){
        while(ch)release(out[--ch]);
        ++poolErrors;return;
      }
    }
    int g=ramp;
    bool down=fadingOut;
    int gain=g;
    uint32_t peak[OUTPUTS]={};
    for(uint32_t i=0;i<n;i++){
      if(down){if(gain>0)--gain;}
      else if(gain<FADE)++gain;
      int scale=gain;
      if(frames-r-i-1<uint32_t(scale))scale=frames-r-i-1;
      const int16_t *row=pcm+(r%CAP+i)*wavChannels;
      int16_t padded[16]={};
      if(wavChannels!=16){memcpy(padded,row,STRIDE);row=padded;}
      int16_t result[8];
      frame13(row,result,scale/512.f);
      // Meter the actual buses after mixing, before analog/Phones level.
      for(int k=0;k<8;k++){
        out[k]->data[i]=result[k];
        uint32_t mag=result[k]<0?-int(result[k]):int(result[k]);
        if(mag>peak[k])peak[k]=mag;
      }
    }
    for(int k=0;k<8;k++)if(peak[k]>peaks[k])peaks[k]=peak[k];
    for(unsigned ch=0;ch<OUTPUTS;ch++){
      int16_t *d=out[ch]->data;
      if(n<BLOCK)memset(d+n,0,(BLOCK-n)*sizeof(*d));
      transmit(out[ch],ch);
      release(out[ch]);
    }
    fencePCM();
    int next=down?g-int(n):g+int(n);
    ramp=next<0?0:next>FADE?FADE:next;
    consumed=r+n;
    if(r+n==frames)runState=ENDED;
    else if(down && !ramp)runState=PAUSED;
  }
};
