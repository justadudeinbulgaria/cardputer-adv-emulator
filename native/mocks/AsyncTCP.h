#pragma once
#include "Arduino.h"
class AsyncClient {};
class AsyncServer { public: explicit AsyncServer(uint16_t p){(void)p;} void begin(){} void end(){} };
