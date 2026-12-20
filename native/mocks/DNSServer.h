#pragma once
#include "Arduino.h"
class DNSServer { public: bool start(uint16_t p, const String &d, const IPAddress &ip){(void)p;(void)d;(void)ip;return true;} void stop(){} void processNextRequest(){} void setErrorReplyCode(int c){(void)c;} void setTTL(uint32_t t){(void)t;} };
#define DNSReplyCode int
