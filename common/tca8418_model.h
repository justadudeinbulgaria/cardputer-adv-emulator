#ifndef TCA8418_MODEL_H
#define TCA8418_MODEL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TCA8418_I2C_DEFAULT_ADDR 0x34u
#define TCA8418_FIFO_CAPACITY    10u

#define TCA8418_REG_CFG_ADDR        0x01u
#define TCA8418_REG_INT_STAT_ADDR   0x02u
#define TCA8418_REG_KEY_LCK_EC_ADDR 0x03u
#ifndef TCA8418_REG_KEY_EVENT_A
#define TCA8418_REG_KEY_EVENT_A     0x04u
#endif
#define TCA8418_REG_KEY_EVENT_J     0x0Du

#define TCA8418_CFG_KE_IEN      0x01u
#define TCA8418_CFG_OVR_FLOW_M  0x08u
#define TCA8418_CFG_INT_CFG     0x10u
#define TCA8418_CFG_OVR_FLOW_IEN 0x20u

#define TCA8418_INT_K_INT       0x01u
#define TCA8418_INT_OVR_FLOW    0x08u
#define TCA8418_LCK_EC_OVERFLOW 0x10u

typedef struct Tca8418State {
    uint8_t regs[0x30];
    uint8_t fifo[TCA8418_FIFO_CAPACITY];
    uint8_t fifo_head;
    uint8_t fifo_count;
    bool overflow;
    uint8_t reg_ptr;
} Tca8418State;

size_t tca8418_state_size(void);
void tca8418_init(Tca8418State *s);
void tca8418_push_key(Tca8418State *s, uint8_t raw_code, bool pressed);
int tca8418_i2c_write(Tca8418State *s, const uint8_t *buf, size_t len);
int tca8418_i2c_read(Tca8418State *s, uint8_t *buf, size_t len);
bool tca8418_irq_active(const Tca8418State *s);

#ifdef __cplusplus
}
#endif

#endif /* TCA8418_MODEL_H */
