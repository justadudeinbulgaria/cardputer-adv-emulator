#pragma once
#include "Arduino.h"
class USBMSC { public: bool begin(uint32_t s, uint16_t bs){(void)s;(void)bs;return true;} void end(){} void vendorID(const char *v){(void)v;} void productID(const char *p){(void)p;} void productRevision(const char *r){(void)r;} void mediaPresent(bool m){(void)m;} template<typename T> void onRead(T c){(void)c;} template<typename T> void onWrite(T c){(void)c;} template<typename T> void onStartStop(T c){(void)c;} };
