#ifndef BRUCEMOD_WIFIUDP_H
#define BRUCEMOD_WIFIUDP_H

#include "Arduino.h"

class UDP : public Stream {
public:
    virtual uint8_t begin(uint16_t) = 0;
    virtual void stop() = 0;
    virtual int beginPacket(IPAddress ip, uint16_t port) = 0;
    virtual int beginPacket(const char *host, uint16_t port) = 0;
    virtual int endPacket() = 0;
    virtual int parsePacket() = 0;
    virtual IPAddress remoteIP() = 0;
    virtual uint16_t remotePort() = 0;
};

class WiFiUDP : public UDP {
public:
    uint8_t begin(uint16_t port) override { (void)port; return 1; }
    uint8_t begin(IPAddress a, uint16_t p) { (void)a; (void)p; return 1; }
    uint8_t beginMulticast(IPAddress a, uint16_t p) { (void)a; (void)p; return 1; }
    void stop() override {}
    int beginPacket(IPAddress ip, uint16_t port) override { (void)ip; (void)port; return 1; }
    int beginPacket(const char *host, uint16_t port) override { (void)host; (void)port; return 1; }
    int endPacket() override { return 1; }
    size_t write(uint8_t b) override { (void)b; return 1; }
    size_t write(const uint8_t *buffer, size_t size) override { (void)buffer; return size; }
    int parsePacket() override { return 0; }
    int available() override { return 0; }
    int read() override { return -1; }
    int read(unsigned char *buffer, size_t len) { (void)buffer; (void)len; return 0; }
    int read(char *buffer, size_t len) { (void)buffer; (void)len; return 0; }
    int peek() override { return -1; }
    void flush() override {}
    IPAddress remoteIP() override { return IPAddress(0, 0, 0, 0); }
    uint16_t remotePort() override { return 0; }
};

#endif
