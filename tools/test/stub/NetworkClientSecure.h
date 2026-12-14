#pragma once
#include "Arduino.h"
#include <string>
// Test double for GitHub: gm holds what the "server" answers.
// The stream serves the release-info answer (apiBody, after an api.github.com GET) or the firmware file (dl, after a download GET).
// apiDropAfter >= 0 cuts the release-info answer off after that many bytes; dropAt/dropAfter does the same for the download.
struct GhMock { int tlsFail=0; int tlsFailN=0; int apiCode=200; std::string apiBody; int dlCode=200; std::string dl; long dlHeaderLen=-1; int apiCalls=0, dlCalls=0; bool dropAt=false; size_t dropAfter=0; std::string lastApiUrl; std::string lastDlUrl; size_t pos=0;
  bool api=false; size_t apos=0; long apiDropAfter=-1; bool apiHold=false; };   // apiHold: was the LED task held when GitHub was asked
extern GhMock gm;
struct NetworkClient {
  size_t lim(){ if(gm.api) return gm.apiDropAfter>=0 ? std::min<size_t>((size_t)gm.apiDropAfter, gm.apiBody.size()) : gm.apiBody.size(); return gm.dropAt ? gm.dropAfter : gm.dl.size(); }
  int available(){ return pos()<lim() ? (int)(lim()-pos()) : 0; }
  bool connected(){ if(gm.api) return !(gm.apiDropAfter>=0 && pos()>=lim()); return !(gm.dropAt && pos()>=gm.dropAfter); }
  size_t readBytes(uint8_t*b,size_t n){ size_t L=lim(); size_t k=0; if(gm.api){ while(k<n && gm.apos<L) b[k++]=(uint8_t)gm.apiBody[gm.apos++]; } else { while(k<n && gm.pos<L) b[k++]=(uint8_t)gm.dl[gm.pos++]; } return k; }
  size_t pos(){ return gm.api ? gm.apos : gm.pos; } };
struct NetworkClientSecure : NetworkClient { int lastError(char*b,size_t n){ snprintf(b,n,"X509 - Certificate verification failed"); return -9984; } void useBuiltinCACertBundle(){} void stop(){} void setHandshakeTimeout(unsigned long){} };
