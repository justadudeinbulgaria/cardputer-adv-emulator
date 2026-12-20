#pragma once
#include "IRremoteESP8266.h"
class IRsend {
public:
    explicit IRsend(uint16_t pin, bool inverted = false, bool use_modulation = true) { (void)pin;(void)inverted;(void)use_modulation; }
    void begin() {}
    bool send(decode_type_t type, uint64_t data, uint16_t nbits = 32, uint16_t repeat = 0) { (void)type;(void)nbits;(void)repeat; rec((uint32_t)data); return true; }
    bool send(decode_type_t type, const unsigned char state[], uint16_t nbytes) { (void)type; rec(nbytes > 0 && state ? state[0] : 0); return true; }
    void sendRaw(const uint16_t buf[], uint16_t len, uint16_t hz) { (void)buf;(void)len; rec(hz); }
    void sendNEC(uint64_t data, uint16_t nbits = 32, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }
    void sendSony(uint64_t data, uint16_t nbits = 12, uint16_t repeat = 2) { (void)nbits;(void)repeat; rec((uint32_t)data); }
    void sendRC5(uint64_t data, uint16_t nbits = 12, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }
    void sendRC6(uint64_t data, uint16_t nbits = 20, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }
    void sendSamsung(uint64_t data, uint16_t nbits = 32, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }
    void sendSAMSUNG(uint64_t data, uint16_t nbits = 32, uint16_t repeat = 0) { sendSamsung(data, nbits, repeat); }
    void sendLG(uint64_t data, uint16_t nbits = 28, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }
    void sendPanasonic(uint16_t address, uint32_t data, uint16_t nbits = 48, uint16_t repeat = 0) { (void)address;(void)nbits;(void)repeat; rec(data); }
    void sendPanasonic64(uint64_t data, uint16_t nbits = 48, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }
    void sendKaseikyo(uint64_t data, uint16_t nbits = 48, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }
    void sendJVC(uint64_t data, uint16_t nbits = 16, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }
    void sendSharpRaw(uint64_t data, uint16_t nbits = 15, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }
    void sendDenon(uint64_t data, uint16_t nbits = 15, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }
    void sendPioneer(uint64_t data, uint16_t nbits = 64, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }
    void sendRCA(uint64_t data, uint16_t nbits = 24, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }
    void sendCoolix(uint64_t data, uint16_t nbits = 24, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }
    void sendWhynter(uint64_t data, uint16_t nbits = 32, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }
    void sendSherwood(uint64_t data, uint16_t nbits = 32, uint16_t repeat = 2) { (void)nbits;(void)repeat; rec((uint32_t)data); }
    uint64_t encodeRC5(uint8_t a, uint8_t c, bool t = false) { return ((uint64_t)a << 6) | c | (t ? 0x800 : 0); }
    uint64_t encodeRC5X(uint8_t a, uint8_t c, bool t = false) { return ((uint64_t)a << 6) | c | (t ? 0x800 : 0); }
    uint64_t encodeRC6(uint32_t a, uint8_t c, uint16_t mode = 0) { (void)mode; return ((uint64_t)a << 8) | c; }
    uint32_t encodeNEC(uint16_t a, uint16_t c) { return ((uint32_t)a << 16) | c; }
    uint32_t encodeSony(uint16_t nbits, uint16_t cmd, uint16_t addr, uint16_t ext = 0) { (void)nbits;(void)ext; return ((uint32_t)addr << 7) | cmd; }
    uint32_t encodeSAMSUNG(uint8_t a, uint8_t c) { return ((uint32_t)a << 16) | c; }
    uint32_t encodeLG(uint16_t a, uint16_t c) { return ((uint32_t)a << 16) | c; }
    uint64_t encodePanasonic(uint16_t m, uint8_t d, uint8_t sd, uint8_t f) { return ((uint64_t)m << 32) | ((uint64_t)d << 16) | ((uint64_t)sd << 8) | f; }
    uint16_t encodeJVC(uint8_t a, uint8_t c) { return ((uint16_t)a << 8) | c; }
    uint16_t encodeSharp(uint16_t a, uint16_t c, uint16_t exp = 1, uint16_t chk = 2, bool MSB = false) { (void)exp;(void)chk;(void)MSB; return (uint16_t)((a << 8) | c); }
private:
    static void rec(uint32_t code) { if (auto *s = native_hal_get_shm()) { s->ir_tx_count++; s->last_ir_code = code; } }
};
