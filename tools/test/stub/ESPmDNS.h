#pragma once
#include "Arduino.h"
struct MDNSClass { bool begin(const char*){return true;} }; extern MDNSClass MDNS;
