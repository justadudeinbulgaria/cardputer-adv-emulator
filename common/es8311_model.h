#ifndef ES8311_MODEL_H
#define ES8311_MODEL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ES8311_I2C_DEFAULT_ADDR 0x18u

typedef struct Es8311State {
    uint8_t regs[256];
    uint8_t reg_ptr;
    uint32_t write_count;
} Es8311State;

size_t es8311_state_size(void);
void es8311_init(Es8311State *s);
int es8311_i2c_write(Es8311State *s, const uint8_t *buf, size_t len);
int es8311_i2c_read(Es8311State *s, uint8_t *buf, size_t len);
bool es8311_speaker_enabled(const Es8311State *s);
bool es8311_mic_enabled(const Es8311State *s);

#ifdef __cplusplus
}
#endif

#endif /* ES8311_MODEL_H */
