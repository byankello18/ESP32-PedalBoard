#pragma once
#include "Arduino.h"
#include <map>
#include <vector>
struct Preferences { static std::map<std::string,std::vector<uint8_t>>& db(){static std::map<std::string,std::vector<uint8_t>> d;return d;}
 bool begin(const char*,bool){return true;}
 size_t getBytesLength(const char*k){return db().count(k)?db()[k].size():0;}
 size_t getBytes(const char*k,void*b,size_t n){memcpy(b,db()[k].data(),n);return n;}
 size_t getString(const char*k,char*v,size_t n){ if(!db().count(k)) return 0; size_t m=db()[k].size(); if(m>=n) m=n-1; memcpy(v,db()[k].data(),m); v[m]=0; return m; }
 size_t putString(const char*k,const char*v){ db()[k].assign((const uint8_t*)v,(const uint8_t*)v+strlen(v)); return strlen(v); }
 uint8_t getUChar(const char*k,uint8_t d){ return db().count(k)&&db()[k].size()?db()[k][0]:d; }
 size_t putUChar(const char*k,uint8_t v){ db()[k].assign(1,v); return 1; }
 bool remove(const char*k){ return db().erase(k)>0; }
 size_t putBytes(const char*k,const void*b,size_t n){db()[k].assign((const uint8_t*)b,(const uint8_t*)b+n);return n;} };
