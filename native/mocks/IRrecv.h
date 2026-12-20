#pragma once
#include "IRremoteESP8266.h"
struct decode_results { decode_type_t decode_type = UNKNOWN; uint64_t value = 0; uint32_t address = 0; uint32_t command = 0; uint16_t bits = 0; volatile uint16_t *rawbuf = nullptr; uint16_t rawlen = 0; bool overflow = false; bool repeat = false; uint8_t state[64]{}; };
class IRrecv {
public:
    IRrecv(uint16_t pin, uint16_t bufsize = 1024, uint8_t timeout = 15, bool save_buffer = false) { (void)pin;(void)bufsize;(void)timeout;(void)save_buffer; }
    void enableIRIn(bool pullup = false) { (void)pullup; }
    void disableIRIn() {}
    void resume() {}
    void setUnknownThreshold(uint16_t length) { (void)length; }
    void setTolerance(uint8_t percent = 25) { (void)percent; }
    bool decode(decode_results *results) { (void)results; return false; }
};
