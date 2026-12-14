#pragma once
#include "NetworkClientSecure.h"
enum followRedirects_t { HTTPC_DISABLE_FOLLOW_REDIRECTS, HTTPC_STRICT_FOLLOW_REDIRECTS, HTTPC_FORCE_FOLLOW_REDIRECTS };
struct HTTPClient { std::string url; std::string body; int sz=-1; NetworkClient nc;
  void setUserAgent(const String&){} void setConnectTimeout(int){} void setTimeout(unsigned short){} void setFollowRedirects(followRedirects_t){}
  bool begin(NetworkClientSecure&, String u){ url=u; return true; } void addHeader(const String&,const String&){}
  int GET(){ if(gm.tlsFail) return -1; if(gm.tlsFailN>0){ gm.tlsFailN--; return -1; } if(url.find("api.github.com")!=std::string::npos){ extern volatile bool ledHold; gm.apiHold=ledHold; gm.apiCalls++; gm.lastApiUrl=url; body=gm.apiBody; sz=(int)body.size(); gm.api=true; gm.apos=0; return gm.apiCode; }
    gm.api=false; gm.dlCalls++; gm.lastDlUrl=url; gm.pos=0; sz = gm.dlHeaderLen>=0 ? (int)gm.dlHeaderLen : (int)gm.dl.size(); return gm.dlCode; }
  int getSize(){ return sz; } String getString(){ return String(body); } NetworkClient* getStreamPtr(){ return &nc; } int writeToStream(Stream*st){ for(size_t i=0;i<body.size();i+=1460){ size_t n=std::min<size_t>(1460,body.size()-i); st->write((const uint8_t*)body.data()+i,n);} return (int)body.size(); } void end(){} };
