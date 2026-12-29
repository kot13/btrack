#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>
struct Matrix13 { float g[16][8]; };
static int atten[7]={};
static bool mutedOut[7]={},paired[3]={};
static int db13(int a){
  return a<=96?-(a+2)/4:-24-(a-96)*3/4;
}
static void defaults13(){
  memset(atten,0,sizeof atten);
  memset(mutedOut,0,sizeof mutedOut);
  memset(paired,0,sizeof paired);
}
static uint8_t routes14[16]={};
static Matrix13 build13(){
  Matrix13 m={};
  for(int o=0;o<8;o++){
    int i=o==7?6:o;
    float gain=(mutedOut[i]||atten[i]==144)?0.f:powf(10.f,db13(atten[i])/20.f);
    for(int i=0;i<16;i++)if(routes14[i]&(1u<<o))m.g[i][o]=gain*0.5f;
  }
  return m;
}
static Matrix13 active13={},target13={},step13={};
static uint32_t remaining13=0;
static volatile uint32_t clips13[8]={};
static void set13(const Matrix13 &m,bool immediate){
  target13=m;
  if(immediate){active13=m;remaining13=0;return;}
  remaining13=512;
  for(int i=0;i<16;i++)for(int o=0;o<8;o++)
    step13.g[i][o]=(m.g[i][o]-active13.g[i][o])/512.f;
}
static inline void frame13(const int16_t *src,int16_t *dst,float fade){
  float sums[8]={};
  for(int i=0;i<16;i++){
    const float x=src[i];
    for(int o=0;o<8;o++){
      float &v=active13.g[i][o];
      if(remaining13)v+=step13.g[i][o];
      sums[o]+=v*x;
    }
  }
  if(remaining13 && --remaining13==0)active13=target13;
  for(int o=0;o<8;o++){
    float y=sums[o]*fade;
    if(y>32767.f){clips13[o]++;y=32767.f;}
    if(y< -32768.f){clips13[o]++;y=-32768.f;}
    dst[o]=int16_t(y);
  }
}
