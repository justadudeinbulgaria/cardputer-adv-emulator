#include "Wire.h"
#include "es8311_model.h"
#include "native_hal.h"
#include "tca8418_model.h"

TwoWire Wire(0);
TwoWire Wire1(1);

static bool is_adv_internal_bus(int sda, int scl) {
    return native_hal_is_adv_profile() && sda == 8 && scl == 9;
}

bool TwoWire::begin(int sda, int scl, uint32_t frequency) {
    (void)frequency;
    if (sda >= 0) _sda = sda;
    if (scl >= 0) _scl = scl;
    _begun = true;
    return true;
}

bool TwoWire::end() {
    _begun = false;
    _tx_buf.clear();
    _rx_buf.clear();
    _rx_idx = 0;
    return true;
}

void TwoWire::beginTransmission(uint8_t address) {
    _tx_addr = address;
    _tx_buf.clear();
}

uint8_t TwoWire::endTransmission(bool sendStop) {
    (void)sendStop;
    if (!_begun) return 4;
    if (is_adv_internal_bus(_sda, _scl)) {
        native_hal_i2c_lock();
        if (_tx_addr == TCA8418_I2C_DEFAULT_ADDR) {
            if (!_tx_buf.empty()) {
                tca8418_i2c_write(native_hal_get_tca8418(), _tx_buf.data(), _tx_buf.size());
                native_hal_sync_tca8418_irq();
            }
            native_hal_i2c_unlock();
            return 0;
        }
        if (_tx_addr == ES8311_I2C_DEFAULT_ADDR) {
            if (!_tx_buf.empty()) {
                es8311_i2c_write(native_hal_get_es8311(), _tx_buf.data(), _tx_buf.size());
                native_hal_sync_es8311_flags();
            }
            native_hal_i2c_unlock();
            return 0;
        }
        native_hal_i2c_unlock();
    }
    return 2; /* NACK on address */
}

uint8_t TwoWire::requestFrom(uint8_t address, size_t size, bool sendStop) {
    (void)sendStop;
    _rx_buf.clear();
    _rx_idx = 0;
    if (!_begun || size == 0) return 0;

    if (is_adv_internal_bus(_sda, _scl)) {
        native_hal_i2c_lock();
        if (address == TCA8418_I2C_DEFAULT_ADDR) {
            _rx_buf.resize(size, 0);
            tca8418_i2c_read(native_hal_get_tca8418(), _rx_buf.data(), size);
            native_hal_sync_tca8418_irq();
            native_hal_i2c_unlock();
            return (uint8_t)size;
        }
        if (address == ES8311_I2C_DEFAULT_ADDR) {
            _rx_buf.resize(size, 0);
            es8311_i2c_read(native_hal_get_es8311(), _rx_buf.data(), size);
            native_hal_i2c_unlock();
            return (uint8_t)size;
        }
        native_hal_i2c_unlock();
    }
    return 0;
}

size_t TwoWire::write(uint8_t data) {
    _tx_buf.push_back(data);
    return 1;
}

size_t TwoWire::write(const uint8_t *data, size_t quantity) {
    if (data && quantity > 0) {
        _tx_buf.insert(_tx_buf.end(), data, data + quantity);
    }
    return quantity;
}

int TwoWire::available() {
    return (_rx_idx < _rx_buf.size()) ? (int)(_rx_buf.size() - _rx_idx) : 0;
}

int TwoWire::read() {
    if (_rx_idx >= _rx_buf.size()) return -1;
    return _rx_buf[_rx_idx++];
}

int TwoWire::peek() {
    if (_rx_idx >= _rx_buf.size()) return -1;
    return _rx_buf[_rx_idx];
}
