#ifndef ST7789_MODEL_H
#define ST7789_MODEL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct St7789State {
    uint16_t *fb_out;          /* Canonical 240x135 RGB565 output buffer */
    volatile uint64_t *seq_out; /* Optional frame_seq pointer incremented on RAMWR pixels */
    uint8_t current_cmd;
    uint8_t param_buf[8];
    uint8_t param_idx;
    uint8_t madctl;
    bool inverted;
    bool sleeping;
    bool display_on;

    uint16_t xs;
    uint16_t xe;
    uint16_t ys;
    uint16_t ye;
    uint16_t cur_x;
    uint16_t cur_y;
    bool hi_byte_buffered;
    uint8_t hi_byte;
} St7789State;

size_t st7789_state_size(void);
void st7789_init(St7789State *s, uint16_t *fb_out_240x135);
void st7789_attach_seq(St7789State *s, volatile uint64_t *seq_out);
void st7789_reset(St7789State *s);
void st7789_spi_byte(St7789State *s, bool dc_data, uint8_t byte);

#ifdef __cplusplus
}
#endif

#endif /* ST7789_MODEL_H */
