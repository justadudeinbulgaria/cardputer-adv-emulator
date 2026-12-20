#include "tca8418_model.h"
#include "cardputer_shm.h"
#include <string.h>

size_t cardputer_shm_size(void) {
    return sizeof(CardputerShm);
}

static void tca8418_sync_status(Tca8418State *s) {
    uint8_t lck = s->regs[TCA8418_REG_KEY_LCK_EC_ADDR] & 0xE0u;
    if (s->overflow) {
        lck |= TCA8418_LCK_EC_OVERFLOW;
    }
    lck |= (s->fifo_count & 0x0Fu);
    s->regs[TCA8418_REG_KEY_LCK_EC_ADDR] = lck;

    if (s->fifo_count > 0) {
        s->regs[TCA8418_REG_INT_STAT_ADDR] |= TCA8418_INT_K_INT;
    }
    if (s->overflow) {
        s->regs[TCA8418_REG_INT_STAT_ADDR] |= TCA8418_INT_OVR_FLOW;
    }
}

size_t tca8418_state_size(void) {
    return sizeof(Tca8418State);
}

void tca8418_init(Tca8418State *s) {
    memset(s, 0, sizeof(*s));
}

void tca8418_push_key(Tca8418State *s, uint8_t raw_code, bool pressed) {
    uint8_t ev = (uint8_t)((raw_code & 0x7Fu) | (pressed ? 0x80u : 0x00u));
    if (s->fifo_count < TCA8418_FIFO_CAPACITY) {
        uint8_t idx = (uint8_t)((s->fifo_head + s->fifo_count) % TCA8418_FIFO_CAPACITY);
        s->fifo[idx] = ev;
        s->fifo_count++;
    } else {
        s->overflow = true;
    }
    s->regs[TCA8418_REG_INT_STAT_ADDR] |= TCA8418_INT_K_INT;
    tca8418_sync_status(s);
}

static uint8_t tca8418_pop_event(Tca8418State *s) {
    if (s->fifo_count == 0) {
        return 0u;
    }
    uint8_t ev = s->fifo[s->fifo_head];
    s->fifo_head = (uint8_t)((s->fifo_head + 1u) % TCA8418_FIFO_CAPACITY);
    s->fifo_count--;
    tca8418_sync_status(s);
    return ev;
}

int tca8418_i2c_write(Tca8418State *s, const uint8_t *buf, size_t len) {
    if (!s || !buf || len == 0) {
        return 0;
    }
    uint8_t reg = buf[0];
    s->reg_ptr = reg;
    if (len == 1) {
        return 0;
    }

    for (size_t i = 1; i < len; ++i) {
        uint8_t val = buf[i];
        uint8_t r = (uint8_t)(reg + (uint8_t)(i - 1u));
        if (r >= sizeof(s->regs)) {
            continue;
        }
        if (r == TCA8418_REG_INT_STAT_ADDR) {
            /* Write-1-to-clear, EXCEPT K_INT remains asserted while FIFO has pending events */
            if (val & TCA8418_INT_OVR_FLOW) {
                s->overflow = false;
                s->regs[TCA8418_REG_INT_STAT_ADDR] &= (uint8_t)~TCA8418_INT_OVR_FLOW;
            }
            if (val & TCA8418_INT_K_INT) {
                if (s->fifo_count == 0) {
                    s->regs[TCA8418_REG_INT_STAT_ADDR] &= (uint8_t)~TCA8418_INT_K_INT;
                } else {
                    s->regs[TCA8418_REG_INT_STAT_ADDR] |= TCA8418_INT_K_INT;
                }
            }
            s->regs[TCA8418_REG_INT_STAT_ADDR] &= (uint8_t)~(val & (uint8_t)~(TCA8418_INT_K_INT | TCA8418_INT_OVR_FLOW));
            tca8418_sync_status(s);
        } else if (r == TCA8418_REG_KEY_LCK_EC_ADDR) {
            s->regs[r] = (uint8_t)((val & 0xE0u) | (s->regs[r] & 0x1Fu));
        } else {
            s->regs[r] = val;
        }
    }
    return 0;
}

int tca8418_i2c_read(Tca8418State *s, uint8_t *buf, size_t len) {
    if (!s || !buf || len == 0) {
        return 0;
    }
    for (size_t i = 0; i < len; ++i) {
        uint8_t r = s->reg_ptr;
        if (r >= TCA8418_REG_KEY_EVENT_A && r <= TCA8418_REG_KEY_EVENT_J) {
            buf[i] = tca8418_pop_event(s);
            /* Key event FIFO reads do NOT auto-increment away from FIFO on burst reads of KEY_EVENT_A */
        } else if (r < sizeof(s->regs)) {
            tca8418_sync_status(s);
            buf[i] = s->regs[r];
            s->reg_ptr = (uint8_t)(r + 1u);
        } else {
            buf[i] = 0u;
        }
    }
    return (int)len;
}

bool tca8418_irq_active(const Tca8418State *s) {
    if (!s) {
        return false;
    }
    uint8_t cfg = s->regs[TCA8418_REG_CFG_ADDR];
    uint8_t istat = s->regs[TCA8418_REG_INT_STAT_ADDR];
    if ((cfg & TCA8418_CFG_KE_IEN) && (istat & TCA8418_INT_K_INT)) {
        return true;
    }
    if ((cfg & TCA8418_CFG_OVR_FLOW_IEN) && (istat & TCA8418_INT_OVR_FLOW)) {
        return true;
    }
    return false;
}
