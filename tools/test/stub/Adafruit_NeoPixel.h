#pragma once
#include "Arduino.h"
#define NEO_RGB 0x06
#define NEO_GRB 0x52
#define NEO_KHZ800 0x0000
class Adafruit_NeoPixel{ public: int n; uint32_t px[64]; int shows=0;
 Adafruit_NeoPixel(int N,int pin,int type):n(N){memset(px,0,sizeof px);} void begin(){} void clear(){memset(px,0,sizeof px);} void show(){shows++;} void setBrightness(uint8_t){}
 void setPixelColor(int i,uint32_t c){ if(i<0||i>=n){puts("PIXEL OUT OF RANGE");abort();} px[i]=c;}
 static uint32_t Color(uint8_t r,uint8_t g,uint8_t b){return ((uint32_t)r<<16)|((uint32_t)g<<8)|b;} };
