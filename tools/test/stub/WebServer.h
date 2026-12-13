#pragma once
#define CONTENT_LENGTH_UNKNOWN ((size_t)-1)
#include "Arduino.h"
#include <map>
#include <functional>
enum HTTPMethod { HTTP_GET, HTTP_POST }; enum HTTPUploadStatus { UPLOAD_FILE_START, UPLOAD_FILE_WRITE, UPLOAD_FILE_END, UPLOAD_FILE_ABORTED };
struct HTTPUpload { HTTPUploadStatus status; String filename; uint8_t buf[1436]; size_t currentSize=0; size_t totalSize=0; };
struct WebServer {
  WebServer(int){} typedef std::function<void(void)> H;
  std::map<std::string,H> get, post, upl; H nf; std::map<std::string,String> args; HTTPUpload up; int code=0; std::string body, ctype; bool begun=false;
  void on(const char*u,H h){get[u]=h;} void on(const char*u,HTTPMethod m,H h){ (m==HTTP_GET?get:post)[u]=h; } void on(const char*u,HTTPMethod m,H h,H up_){ post[u]=h; upl[u]=up_; }
  void onNotFound(H h){nf=h;} void begin(){begun=true;} void handleClient(){}
  void send(int c,const char*t,const String&b){code=c;ctype=t;body=b;} void send(int c,const char*t,const char*b){code=c;ctype=t;body=b;}
  std::map<std::string,String> hdr; std::map<std::string,std::string> sent;     // request headers the test sets / response headers the unit sent
  void collectHeaders(const char**,size_t){} String header(const char*n){ return hdr.count(n)?hdr[n]:String(""); }
  void sendHeader(const char*n,const char*v,bool=false){ sent[n]=v; } bool hasArg(const char*n){ return args.count(n)>0; } String arg(const char*n){ return args.count(n)?args[n]:String(""); } HTTPUpload& upload(){return up;}
  void setContentLength(size_t){} HTTPMethod method(){return HTTP_GET;} String uri(){return String("/");} void sendContent_P(const char*b){body+=b;} void sendContent(const char*b){body+=b;} void sendContent(const char*b,size_t n){body.append(b,n);}
  void req(const char*m,const char*u){ sent.clear(); auto&mp=(strcmp(m,"GET")==0?get:post); if(mp.count(u)) mp[u](); else if(nf) nf(); }
};
