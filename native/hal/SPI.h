#ifndef BRUCEMOD_SPI_H
#define BRUCEMOD_SPI_H

#include "Arduino.h"

#define SPI_MODE0 0x00
#define SPI_MODE1 0x01
#define SPI_MODE2 0x02
#define SPI_MODE3 0x03
#define MSBFIRST  1
#define LSBFIRST  0
#define SPI_MSBFIRST 1
#define SPI_LSBFIRST 0
#define FSPI      1
#define HSPI      2
#define VSPI      3
#define SPI_CLOCK_DIV2  2
#define SPI_CLOCK_DIV4  4
#define SPI_CLOCK_DIV8  8
#define SPI_CLOCK_DIV16 16

class SPISettings {
public:
    uint32_t _clock = 1000000;
    uint8_t _bitOrder = MSBFIRST;
    uint8_t _dataMode = SPI_MODE0;
    SPISettings() = default;
    SPISettings(uint32_t clock, uint8_t bitOrder, uint8_t dataMode)
        : _clock(clock), _bitOrder(bitOrder), _dataMode(dataMode) {}
};

class SPIClass {
private:
    uint8_t _spi_num = FSPI;

public:
    explicit SPIClass(uint8_t spi_bus = FSPI) : _spi_num(spi_bus) {}
    bool begin(int8_t sck = -1, int8_t miso = -1, int8_t mosi = -1, int8_t ss = -1) {
        (void)sck; (void)miso; (void)mosi; (void)ss;
        return true;
    }
    void end() {}
    void setHwCs(bool use) { (void)use; }
    void setBitOrder(uint8_t bitOrder) { (void)bitOrder; }
    void setDataMode(uint8_t dataMode) { (void)dataMode; }
    void setFrequency(uint32_t freq) { (void)freq; }
    void setClockDivider(uint32_t div) { (void)div; }
    void beginTransaction(SPISettings settings) { (void)settings; }
    void endTransaction(void) {}
    uint8_t transfer(uint8_t data) { (void)data; return 0xFF; }
    uint16_t transfer16(uint16_t data) { (void)data; return 0xFFFF; }
    void transfer(void *data, uint32_t size) { (void)data; (void)size; }
    void writeBytes(const uint8_t *data, uint32_t size) { (void)data; (void)size; }
};

extern SPIClass SPI;

#endif /* BRUCEMOD_SPI_H */
