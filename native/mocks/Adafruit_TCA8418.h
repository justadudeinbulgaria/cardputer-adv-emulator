#ifndef BRUCEMOD_ADAFRUIT_TCA8418_H
#define BRUCEMOD_ADAFRUIT_TCA8418_H

#include "Arduino.h"
#include "Wire.h"

#define TCA8418_DEFAULT_ADDR    0x34
#define TCA8418_REG_CFG         0x01
#define TCA8418_REG_INT_STAT    0x02
#define TCA8418_REG_KEY_LCK_EC  0x03
#ifndef TCA8418_REG_KEY_EVENT_A
#define TCA8418_REG_KEY_EVENT_A 0x04
#endif
#define TCA8418_REG_KP_GPIO_1   0x1D
#define TCA8418_REG_KP_GPIO_2   0x1E
#define TCA8418_REG_KP_GPIO_3   0x1F

#define TCA8418_REG_CFG_KE_IEN  0x01
#define TCA8418_REG_CFG_GPI_IEN 0x02

class Adafruit_TCA8418 {
private:
    TwoWire *_wire = nullptr;
    uint8_t _addr = TCA8418_DEFAULT_ADDR;

public:
    Adafruit_TCA8418() = default;

    bool begin(uint8_t address = TCA8418_DEFAULT_ADDR, TwoWire *wire = &Wire) {
        _addr = address;
        _wire = wire;
        if (!_wire) return false;
        _wire->beginTransmission(_addr);
        return _wire->endTransmission() == 0;
    }

    void writeRegister(uint8_t reg, uint8_t value) {
        if (!_wire) return;
        _wire->beginTransmission(_addr);
        _wire->write(reg);
        _wire->write(value);
        _wire->endTransmission();
    }

    uint8_t readRegister(uint8_t reg) {
        if (!_wire) return 0;
        _wire->beginTransmission(_addr);
        _wire->write(reg);
        _wire->endTransmission(false);
        if (_wire->requestFrom(_addr, (size_t)1) == 1) {
            return (uint8_t)_wire->read();
        }
        return 0;
    }

    bool matrix(uint8_t rows, uint8_t columns) {
        if (rows > 8 || columns > 10) return false;
        uint8_t rmask = (uint8_t)((1u << rows) - 1u);
        uint16_t cmask = (uint16_t)((1u << columns) - 1u);
        writeRegister(TCA8418_REG_KP_GPIO_1, rmask);
        writeRegister(TCA8418_REG_KP_GPIO_2, (uint8_t)(cmask & 0xFFu));
        writeRegister(TCA8418_REG_KP_GPIO_3, (uint8_t)((cmask >> 8) & 0x03u));
        return true;
    }

    uint8_t available() {
        return readRegister(TCA8418_REG_KEY_LCK_EC) & 0x0Fu;
    }

    uint8_t getEvent() {
        return readRegister(TCA8418_REG_KEY_EVENT_A);
    }

    uint8_t flush() {
        uint8_t count = 0;
        while (getEvent() != 0 && count < 16) {
            count++;
        }
        writeRegister(TCA8418_REG_INT_STAT, 0x1F);
        return count;
    }

    void enableInterrupts() {
        uint8_t cfg = readRegister(TCA8418_REG_CFG);
        cfg |= (TCA8418_REG_CFG_KE_IEN | TCA8418_REG_CFG_GPI_IEN);
        writeRegister(TCA8418_REG_CFG, cfg);
    }

    void disableInterrupts() {
        uint8_t cfg = readRegister(TCA8418_REG_CFG);
        cfg &= (uint8_t)~(TCA8418_REG_CFG_KE_IEN | TCA8418_REG_CFG_GPI_IEN);
        writeRegister(TCA8418_REG_CFG, cfg);
    }
};

#endif /* BRUCEMOD_ADAFRUIT_TCA8418_H */
