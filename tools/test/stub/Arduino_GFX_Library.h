#pragma once
#include "Arduino.h"
#define GFX_NOT_DEFINED -1
extern uint16_t FB[480*320]; extern long fbPush;
struct Arduino_DataBus{};
struct Arduino_ESP32SPI: Arduino_DataBus{ Arduino_ESP32SPI(int,int,int,int,int){} };
struct Arduino_GFX{ virtual ~Arduino_GFX(){}
 bool begin(){return true;}
 void fillScreen(uint16_t c){ for(int i=0;i<480*320;i++) FB[i]=c; }
 void drawPixel(int x,int y,uint16_t c){ if(x<0||y<0||x>=480||y>=320){puts("drawPixel OOB");abort();} FB[y*480+x]=c; }
 void draw16bitRGBBitmap(int x,int y,uint16_t*b,int w,int h){ fbPush++; if(x<0||y<0||x+w>480||y+h>320){printf("bitmap OOB %d %d %d %d\n",x,y,w,h);abort();} for(int j=0;j<h;j++) for(int i=0;i<w;i++) FB[(y+j)*480+x+i]=b[j*w+i]; }
 void drawBitmap(int x,int y,const uint8_t*b,int w,int h,uint16_t c){}
};
struct Arduino_ST7796: Arduino_GFX{ Arduino_ST7796(Arduino_DataBus*,int,int){} };
