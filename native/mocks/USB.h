#pragma once
#include "Arduino.h"
class ESPUSB {
public:
    bool begin() { return true; }
    bool enableDFU() { return true; }
    void VID(uint16_t v) { (void)v; }
    void PID(uint16_t p) { (void)p; }
    void productName(const char *s) { (void)s; }
    void manufacturerName(const char *s) { (void)s; }
    void serialNumber(const char *s) { (void)s; }
    void usbClass(uint8_t c) { (void)c; }
    void usbSubClass(uint8_t c) { (void)c; }
    void usbProtocol(uint8_t p) { (void)p; }
    void usbAttributes(uint8_t a) { (void)a; }
    void usbPower(uint16_t m) { (void)m; }
    void webUSB(bool e) { (void)e; }
    template<typename T> void onEvent(T cb) { (void)cb; }
    template<typename T> void onEvent(int ev, T cb) { (void)ev;(void)cb; }
};
extern ESPUSB USB;
