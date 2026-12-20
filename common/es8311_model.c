#include "es8311_model.h"
#include <string.h>

size_t es8311_state_size(void) {
    return sizeof(Es8311State);
}

void es8311_init(Es8311State *s) {
    memset(s, 0, sizeof(*s));
    /* Reset defaults: DAC powered down (0x12 != 0x00), CSM off (0x00 == 0x00), analog off (0x0D == 0xFC) */
    s->regs[0x0D] = 0xFCu;
    s->regs[0x0E] = 0x6Au;
    s->regs[0x12] = 0x02u;
    /* Chip ID registers 0xFD=0x83, 0xFE=0x11 */
    s->regs[0xFD] = 0x83u;
    s->regs[0xFE] = 0x11u;
}

int es8311_i2c_write(Es8311State *s, const uint8_t *buf, size_t len) {
    if (!s || !buf || len == 0) {
        return 0;
    }
    s->reg_ptr = buf[0];
    for (size_t i = 1; i < len; ++i) {
        uint8_t r = (uint8_t)(s->reg_ptr + (uint8_t)(i - 1u));
        s->regs[r] = buf[i];
        s->write_count++;
    }
    return 0;
}

int es8311_i2c_read(Es8311State *s, uint8_t *buf, size_t len) {
    if (!s || !buf || len == 0) {
        return 0;
    }
    for (size_t i = 0; i < len; ++i) {
        buf[i] = s->regs[s->reg_ptr++];
    }
    return (int)len;
}

bool es8311_speaker_enabled(const Es8311State *s) {
    if (!s) {
        return false;
    }
    /* interface.cpp:419-425 sets 0x00=0x80 (CSM on), 0x0D=0x01 (analog on), 0x12=0x00 (DAC on), 0x13=0x10 (HP drive) */
    bool csm_on = (s->regs[0x00] & 0x80u) != 0u;
    bool analog_on = (s->regs[0x0D] == 0x01u);
    bool dac_on = (s->regs[0x12] == 0x00u) && ((s->regs[0x13] & 0x10u) != 0u);
    return csm_on && analog_on && dac_on;
}

bool es8311_mic_enabled(const Es8311State *s) {
    if (!s) {
        return false;
    }
    /* interface.cpp:445-451 sets 0x00=0x80, 0x0D=0x01, 0x0E=0x02 (PGA+ADC mod on) */
    bool csm_on = (s->regs[0x00] & 0x80u) != 0u;
    bool analog_on = (s->regs[0x0D] == 0x01u);
    bool adc_on = (s->regs[0x0E] == 0x02u);
    return csm_on && analog_on && adc_on;
}
