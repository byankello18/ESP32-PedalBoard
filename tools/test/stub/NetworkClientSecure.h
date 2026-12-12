#pragma once
#include "Arduino.h"
#include <string>
// Test double for GitHub: gm holds what the "server" answers.
struct GhMock { int tlsFail=0; int tlsFailN=0; int apiCode=200; std::string apiBody; int dlCode=200; std::string dl; long dlHeaderLen=-1; int apiCalls=0, dlCalls=0; bool dropAt=false; size_t dropAfter=0; std::string lastApiUrl; std::string lastDlUrl; size_t pos=0; };
extern GhMock gm;
struct NetworkClient { int available(){ size_t lim = gm.dropAt ? gm.dropAfter : gm.dl.size(); return pos()<lim ? (int)(lim-pos()) : 0; } bool connected(){ return !(gm.dropAt && pos()>=gm.dropAfter); }
  size_t readBytes(uint8_t*b,size_t n){ size_t lim = gm.dropAt ? gm.dropAfter : gm.dl.size(); size_t k=0; while(k<n && gm.pos<lim){ b[k++]=(uint8_t)gm.dl[gm.pos++]; } return k; } size_t pos(){return gm.pos;} };
struct NetworkClientSecure : NetworkClient { int lastError(char*b,size_t n){ snprintf(b,n,"X509 - Certificate verification failed"); return -9984; } void useBuiltinCACertBundle(){} void stop(){} void setHandshakeTimeout(unsigned long){} };
