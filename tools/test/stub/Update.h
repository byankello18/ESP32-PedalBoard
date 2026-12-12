#pragma once
#include "Arduino.h"
#define UPDATE_SIZE_UNKNOWN 0xFFFFFFFF
struct UpdateClass { bool run=false, err=false; size_t total=0; bool failBegin=false;
  bool begin(size_t){ if(failBegin){err=true;return false;} run=true; err=false; total=0; return true; } size_t write(uint8_t*,size_t n){ total+=n; return n; }
  bool end(bool=false){ run=false; return !err; } bool hasError(){return err;} const char* errorString(){return err?"Not enough space":"No Error";} void abort(){run=false;} bool isRunning(){return run;} }; extern UpdateClass Update;
