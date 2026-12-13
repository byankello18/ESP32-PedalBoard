#pragma once
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string>
#include <deque>
#include <math.h>
#include <initializer_list>
#include "pgmspace.h"
#define LOW 0
#define HIGH 1
#define OUTPUT 1
#define INPUT 0
#define INPUT_PULLUP 2
#define SERIAL_8N1 0x800001c
#define constrain(a,lo,hi) ((a)<(lo)?(lo):((a)>(hi)?(hi):(a)))
void pinMode(int,int); void digitalWrite(int,int); int digitalRead(int); void delay(int); void delayMicroseconds(int); unsigned long millis();
struct HardwareSerial {
  std::deque<uint8_t> in; std::string out;
  void begin(int,int=0,int=-1,int=-1){}
  int available(){return in.size();} int read(){int b=in.front();in.pop_front();return b;}
  size_t write(const uint8_t*p,size_t n){out.append((const char*)p,n);return n;}
  size_t write(uint8_t b){out.push_back((char)b);return 1;}
  void print(const char*s){out+=s;} void println(const char*s){out+=s;out+="\n";} void println(){out+="\n";}
  void printf(const char*f,...){char b[512];va_list a;va_start(a,f);vsnprintf(b,512,f,a);va_end(a);out+=b;}
  void feed(const char*s){for(;*s;s++)in.push_back(*s);} void feedb(std::initializer_list<int> l){for(int x:l)in.push_back(x);}
};
extern HardwareSerial Serial, Serial1, Serial2;

struct EspStub{ unsigned getFreeHeap(){return 200000;} unsigned getMaxAllocHeap(){return 110000;} unsigned getSketchSize(){return 1229580;} unsigned getFreeSketchSpace(){return 1966080;} void restart(){ restarted=true; } bool restarted=false; }; extern EspStub ESP;
struct String : std::string { String(){} String(const char*s):std::string(s?s:""){} String(const std::string&s):std::string(s){} unsigned length() const {return (unsigned)size();} String substring(int a,int b) const {return String(std::string::substr(a,b-a).c_str());} String& operator+=(const char*s){std::string::append(s);return *this;} String& operator+=(char c){std::string::push_back(c);return *this;} String& operator+=(const String&s){std::string::append(s);return *this;} long toInt() const {return atol(c_str());} void reserve(unsigned n){std::string::reserve(n);} int indexOf(const char*t,int from=0) const {size_t r=find(t,from); return r==npos?-1:(int)r;} int indexOf(char c,int from=0) const {size_t r=find(c,from); return r==npos?-1:(int)r;} bool startsWith(const char*t) const {return rfind(t,0)==0;} bool endsWith(const char*t) const {size_t n=strlen(t); return size()>=n && compare(size()-n,n,t)==0;} String substring(int a) const {return String(std::string::substr(a).c_str());} };
unsigned long esp_random(); void randomSeed(unsigned long); long random(long a,long b);
typedef void (*TaskFunction_t)(void*);
inline TaskFunction_t g_ledTask=nullptr;                       // the LED keep-alive task (not run by the simulation: it loops forever)
typedef void* TaskHandle_t;
inline int xTaskCreatePinnedToCore(TaskFunction_t f,const char*n,int,void*,int,void*h,int){ extern TaskFunction_t g_task; if(n&&!strcmp(n,"leds")) g_ledTask=f; else g_task=f; if(h) *(TaskHandle_t*)h=(void*)f; return 1; }
inline unsigned uxTaskGetStackHighWaterMark(TaskHandle_t){ return 1000; }
inline void (*g_delayHook)()=nullptr;
inline void vTaskDelay(int){ if(g_delayHook) g_delayHook(); }
typedef void* SemaphoreHandle_t; inline int g_semTaken=0;           // single-threaded simulation: the lock is always free
#define pdTRUE 1
#define pdMS_TO_TICKS(ms) (ms)
inline SemaphoreHandle_t xSemaphoreCreateMutex(){ static int m; return &m; }
inline int xSemaphoreTake(SemaphoreHandle_t,int){ g_semTaken++; return pdTRUE; }
inline int xSemaphoreGive(SemaphoreHandle_t){ g_semTaken--; return pdTRUE; }
#define SET_LOOP_TASK_STACK_SIZE(sz)
// RMT (the LED strips): counts channel set-ups and frames sent per pin
typedef struct { uint32_t duration0 : 15; uint32_t level0 : 1; uint32_t duration1 : 15; uint32_t level1 : 1; } rmt_data_t;
#define RMT_TX_MODE 1
#define RMT_MEM_NUM_BLOCKS_1 1
#define RMT_WAIT_FOR_EVER 0xFFFFFFFF
inline int g_rmtInit=0, g_rmtWrites[64]={0}; inline bool g_rmtFail=false; inline uint32_t g_rmtLastBits=0; inline rmt_data_t g_rmtFirst;
inline bool rmtInit(int pin,int,int,uint32_t){ if(g_rmtFail) return false; g_rmtInit++; (void)pin; return true; }
inline bool rmtWrite(int pin,const rmt_data_t*d,size_t n,uint32_t){ if(pin>=0&&pin<64) g_rmtWrites[pin]++; g_rmtLastBits=(uint32_t)n; if(n) g_rmtFirst=d[0]; return true; }

#include <time.h>
static inline void configTime(long,int,const char*,const char* =nullptr){}

#ifndef STUB_STREAM
#define STUB_STREAM
struct Print { virtual ~Print(){} virtual size_t write(uint8_t)=0; virtual size_t write(const uint8_t*b,size_t n){ for(size_t i=0;i<n;i++) write(b[i]); return n; } virtual void flush(){} };
struct Stream : Print { virtual int available()=0; virtual int read()=0; virtual int peek()=0; };
#endif
