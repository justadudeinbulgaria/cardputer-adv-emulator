#ifndef BRUCEMOD_WIRE_H
#define BRUCEMOD_WIRE_H

#include "Arduino.h"
#include <vector>

class TwoWire : public Stream {
private:
    int _bus_num = 0;
    int _sda = -1;
    int _scl = -1;
    bool _begun = false;
    uint8_t _tx_addr = 0;
    std::vector<uint8_t> _tx_buf;
    std::vector<uint8_t> _rx_buf;
    size_t _rx_idx = 0;

public:
    explicit TwoWire(int bus_num = 0) : _bus_num(bus_num) {}
    bool begin(int sda = -1, int scl = -1, uint32_t frequency = 0);
    bool end();
    void setClock(uint32_t freq) { (void)freq; }
    void setTimeOut(uint16_t timeOutMillis) { (void)timeOutMillis; }
    bool setPins(int sda, int scl) {
        _sda = sda;
        _scl = scl;
        return true;
    }

    void beginTransmission(uint8_t address);
    uint8_t endTransmission(bool sendStop = true);
    uint8_t requestFrom(uint8_t address, size_t size, bool sendStop);
    uint8_t requestFrom(uint8_t address, size_t size) { return requestFrom(address, size, true); }
    uint8_t requestFrom(uint8_t address, uint8_t size, uint8_t sendStop) { return requestFrom(address, (size_t)size, sendStop != 0); }
    uint8_t requestFrom(uint8_t address, uint8_t size) { return requestFrom(address, (size_t)size, true); }
    uint8_t requestFrom(int address, int size, int sendStop) { return requestFrom((uint8_t)address, (size_t)size, sendStop != 0); }
    uint8_t requestFrom(int address, int size) { return requestFrom((uint8_t)address, (size_t)size, true); }

    size_t write(uint8_t data) override;
    size_t write(const uint8_t *data, size_t quantity) override;
    int available() override;
    int read() override;
    int peek() override;
    void flush() override {}
};

extern TwoWire Wire;
extern TwoWire Wire1;

#endif /* BRUCEMOD_WIRE_H */
