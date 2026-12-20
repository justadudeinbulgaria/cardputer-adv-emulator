#ifndef BRUCEMOD_WIFICLIENT_H
#define BRUCEMOD_WIFICLIENT_H

#include "Arduino.h"
#include <memory>
#include <vector>

class Client : public Stream {
public:
    virtual int connect(IPAddress ip, uint16_t port) = 0;
    virtual int connect(const char *host, uint16_t port) = 0;
    virtual void stop() = 0;
    virtual uint8_t connected() = 0;
    virtual operator bool() = 0;
};

struct NativeTcpSocketState {
    int fd = -1;
    bool open = false;
    std::vector<uint8_t> rxBuf;
    size_t rxPos = 0;
    ~NativeTcpSocketState();
};

class WiFiClient : public Client {
protected:
    std::shared_ptr<NativeTcpSocketState> _sock;

public:
    WiFiClient();
    int connect(IPAddress ip, uint16_t port) override;
    int connect(const char *host, uint16_t port) override;
    int connect(IPAddress ip, uint16_t port, int32_t timeout_ms);
    int connect(const char *host, uint16_t port, int32_t timeout_ms);
    size_t write(uint8_t b) override;
    size_t write(const uint8_t *buf, size_t size) override;
    int available() override;
    int read() override;
    int read(uint8_t *buf, size_t size);
    int peek() override;
    void flush() override {}
    void stop() override;
    uint8_t connected() override;
    operator bool() override { return connected() != 0; }
    IPAddress remoteIP() const { return IPAddress(127, 0, 0, 1); }
    uint16_t remotePort() const { return 0; }
    void setNoDelay(bool nodelay) { (void)nodelay; }
    void injectRxBytes(const uint8_t *data, size_t len);
};

class WiFiServer {
public:
    explicit WiFiServer(uint16_t port = 80, uint8_t max_clients = 4) { (void)port; (void)max_clients; }
    void begin(uint16_t port = 0) { (void)port; }
    void end() {}
    void stop() {}
    void close() {}
    WiFiClient available() { return WiFiClient(); }
    WiFiClient accept() { return WiFiClient(); }
    bool hasClient() { return false; }
    void setNoDelay(bool nodelay) { (void)nodelay; }
    operator bool() const { return false; }
};

#endif /* BRUCEMOD_WIFICLIENT_H */
