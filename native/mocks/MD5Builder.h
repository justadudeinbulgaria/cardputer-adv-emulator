#pragma once
#include "Arduino.h"
#include "FS.h"
class MD5Builder { public: void begin(){} void add(const uint8_t *d, uint16_t l){(void)d;(void)l;} void add(const String &s){(void)s;} bool addStream(Stream &s, const size_t maxLen){(void)s;(void)maxLen;return true;} void calculate(){} void getBytes(uint8_t *b){if(b)memset(b,0,16);} String toString(){return "00000000000000000000000000000000";} };
