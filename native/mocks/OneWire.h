#pragma once
#include "Arduino.h"
class OneWire {
public:
    OneWire() = default;
    explicit OneWire(uint8_t pin) { begin(pin); }
    void begin(uint8_t pin) { (void)pin; }
    uint8_t reset(void) { return 0; }
    void select(const uint8_t rom[8]) { (void)rom; }
    void skip(void) {}
    void write(uint8_t v, uint8_t power = 0) { (void)v;(void)power; }
    void write_bytes(const uint8_t *buf, uint16_t count, bool power = false) { (void)buf;(void)count;(void)power; }
    uint8_t read(void) { return 0; }
    void read_bytes(uint8_t *buf, uint16_t count) { if (buf && count) memset(buf, 0, count); }
    void write_bit(uint8_t v) { (void)v; }
    uint8_t read_bit(void) { return 0; }
    void depower(void) {}
    void reset_search() {}
    void target_search(uint8_t family_code) { (void)family_code; }
    bool search(uint8_t *newAddr, bool search_mode = true) { (void)newAddr;(void)search_mode; return false; }
    static uint8_t crc8(const uint8_t *addr, uint8_t len) {
        uint8_t crc = 0;
        while (len--) {
            uint8_t inbyte = *addr++;
            for (uint8_t i = 8; i; i--) {
                uint8_t mix = (crc ^ inbyte) & 0x01;
                crc >>= 1;
                if (mix) crc ^= 0x8C;
                inbyte >>= 1;
            }
        }
        return crc;
    }
};
