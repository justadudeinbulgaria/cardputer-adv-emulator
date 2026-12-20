#pragma once
#include "Arduino.h"
#include "WiFiUdp.h"
class NTPClient {
public:
    NTPClient(UDP &udp) { (void)udp; }
    NTPClient(UDP &udp, const char *poolServerName, long timeOffset = 0, unsigned long updateInterval = 60000) { (void)udp;(void)poolServerName;(void)timeOffset;(void)updateInterval; }
    void begin() {}
    void end() {}
    bool update() { return false; }
    bool forceUpdate() { return false; }
    void setTimeOffset(int timeOffset) { (void)timeOffset; }
    unsigned long getEpochTime() const { return (unsigned long)time(nullptr); }
    String getFormattedTime() const { return "12:00:00"; }
};
