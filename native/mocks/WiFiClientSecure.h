#ifndef BRUCEMOD_WIFICLIENTSECURE_H
#define BRUCEMOD_WIFICLIENTSECURE_H

#include "WiFiClient.h"

class WiFiClientSecure : public WiFiClient {
public:
    void setInsecure() {}
    void setCACert(const char *rootCA) { (void)rootCA; }
    void setCertificate(const char *client_ca) { (void)client_ca; }
    void setPrivateKey(const char *private_key) { (void)private_key; }
    void setHandshakeTimeout(unsigned long seconds) { (void)seconds; }
};

#endif
