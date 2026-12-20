#pragma once
#include "Arduino.h"
class WireGuard {
public:
    bool begin(const IPAddress &localIP, const IPAddress &Subnet, const IPAddress &Gateway, const char *privateKey, const char *remotePeerAddress, const char *remotePeerPublicKey, uint16_t remotePeerPort) { (void)localIP;(void)Subnet;(void)Gateway;(void)privateKey;(void)remotePeerAddress;(void)remotePeerPublicKey;(void)remotePeerPort; return false; }
    bool begin(const IPAddress &localIP, const char *privateKey, const char *remotePeerAddress, const char *remotePeerPublicKey, uint16_t remotePeerPort) { (void)localIP;(void)privateKey;(void)remotePeerAddress;(void)remotePeerPublicKey;(void)remotePeerPort; return false; }
    void end() {}
    bool is_initialized() const { return false; }
};
