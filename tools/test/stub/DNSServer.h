#pragma once
#include "WiFi.h"
enum class DNSReplyCode { NoError=0 };
struct DNSServer { void setErrorReplyCode(DNSReplyCode){} bool start(int,const char*,IPAddress){return true;} void stop(){} void processNextRequest(){} };
