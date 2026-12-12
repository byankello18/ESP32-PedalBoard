#pragma once
#include "Arduino.h"
enum { WIFI_OFF=0, WIFI_STA=1, WIFI_AP=2, WIFI_AP_STA=3 }; enum { WL_IDLE=0, WL_NO_SSID_AVAIL=1, WL_CONNECT_FAILED=4, WL_CONNECTED=3, WL_DISCONNECTED=6 }; enum { WIFI_AUTH_OPEN=0, WIFI_AUTH_WPA2_PSK=3 };
typedef int WiFiEvent_t; enum { ARDUINO_EVENT_WIFI_STA_DISCONNECTED=5 };
struct WiFiEventInfo_t { struct { int reason; } wifi_sta_disconnected; };
struct IPAddress { String toString() const { return s; } String s="0.0.0.0"; };
struct WiFiClass {
  int st=WL_DISCONNECTED; int md=0; int nNets=0; String nets[4]={"HomeNet","Neighbor","HomeNet","Cafe"}; int rssis[4]={-60,-80,-72,-90};
  String lastSsid, lastPass; bool apOn=false; int scans=0; bool autoJoin=false; bool dnsFail=false;
  void onEvent(void(*)(WiFiEvent_t,WiFiEventInfo_t),int){}
  void mode(int m){md=m;} void setHostname(const char*){} void setSleep(bool){}
  bool softAP(const char*,const char*){apOn=true;return true;} IPAddress softAPIP(){IPAddress i; i.s="192.168.4.1"; return i;} bool softAPdisconnect(bool){apOn=false;return true;}
  int begin(const char*s,const char*p){lastSsid=s;lastPass=p; if(autoJoin) st=WL_CONNECTED; return 6;} void disconnect(bool=false,bool=false){st=WL_DISCONNECTED;} void reconnect(){}
  bool hostByName(const char*,IPAddress&ip){ if(dnsFail) return false; ip.s="140.82.112.5"; return true; } IPAddress dnsIP(){IPAddress i; i.s="192.168.18.1"; return i;}
  int status(){return st;} IPAddress localIP(){IPAddress i; i.s="192.168.18.57"; return i;} int RSSI(int i=-1){ return i<0?-60:rssis[i]; }
  int scanNetworks(){scans++;return 4;} String SSID(int i){return nets[i];} String SSID(){return String("HomeNet");} int encryptionType(int i){return i==3?WIFI_AUTH_OPEN:WIFI_AUTH_WPA2_PSK;} void scanDelete(){}
}; extern WiFiClass WiFi;
