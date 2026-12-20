#pragma once
#include "Arduino.h"
class MDNSResponder { public: bool begin(const char *h){(void)h;return true;} void end(){} void addService(const char *s, const char *p, uint16_t port){(void)s;(void)p;(void)port;} };
extern MDNSResponder MDNS;
