#pragma once
#include "Arduino.h"
struct MDNSClass { bool on=false; int ends=0; bool begin(const char*){on=true;return true;} void end(){on=false;ends++;} }; extern MDNSClass MDNS;
