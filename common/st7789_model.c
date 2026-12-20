#include "st7789_model.h"
#include <string.h>

#define ST7789_W 240u
#define ST7789_H 135u

/* MADCTL bits */
#define MADCTL_MY 0x80u
#define MADCTL_MX 0x40u
#define MADCTL_MV 0x20u

size_t st7789_state_size(void) {
    return sizeof(St7789State);
}

void st7789_reset(St7789State *s) {
    uint16_t *fb = s->fb_out;
    volatile uint64_t *seq = s->seq_out;
    memset(s, 0, sizeof(*s));
    s->fb_out = fb;
    s->seq_out = seq;
    s->madctl = MADCTL_MX | MADCTL_MV; /* Default ROTATION=1 landscape */
    s->sleeping = true;
    s->display_on = true;
    s->xs = 40;
    s->xe = 279;
    s->ys = 53;
    s->ye = 187;
    s->cur_x = s->xs;
    s->cur_y = s->ys;
}

void st7789_init(St7789State *s, uint16_t *fb_out_240x135) {
    memset(s, 0, sizeof(*s));
    s->fb_out = fb_out_240x135;
    st7789_reset(s);
}

void st7789_attach_seq(St7789State *s, volatile uint64_t *seq_out) {
    if (s) {
        s->seq_out = seq_out;
    }
}

static void st7789_get_offsets(uint8_t madctl, int *colstart, int *rowstart, bool *landscape) {
    /* Matches lib/TFT_eSPI/TFT_Drivers/ST7789_2_Rotation.h for 135x240 panel */
    bool mv = (madctl & MADCTL_MV) != 0u;
    bool mx = (madctl & MADCTL_MX) != 0u;
    bool my = (madctl & MADCTL_MY) != 0u;
    *landscape = mv;
    if (mv) {
        *colstart = 40;
        *rowstart = (mx && !my) ? 53 : 52;
    } else {
        *rowstart = 40;
        *colstart = (mx && my) ? 53 : 52;
    }
}

static void st7789_plot_pixel(St7789State *s, uint16_t rgb565) {
    if (!s->fb_out) {
        return;
    }
    int colstart = 0;
    int rowstart = 0;
    bool landscape = true;
    st7789_get_offsets(s->madctl, &colstart, &rowstart, &landscape);

    int lx = (int)s->cur_x - colstart;
    int ly = (int)s->cur_y - rowstart;

    int out_x = lx;
    int out_y = ly;
    if (!landscape) {
        /* Map portrait (135x240) into canonical 240x135 buffer rotated 90 deg */
        out_x = ly;
        out_y = (int)ST7789_H - 1 - lx;
    }

    if (out_x >= 0 && out_x < (int)ST7789_W && out_y >= 0 && out_y < (int)ST7789_H) {
        /* Cardputer's ST7789V2 IPS glass requires INVON (0x21) for normal polarity, so store RGB565 directly. */
        s->fb_out[(size_t)out_y * ST7789_W + (size_t)out_x] = rgb565;
        if (s->seq_out) {
            __atomic_fetch_add(s->seq_out, 1u, __ATOMIC_RELEASE);
        }
    }

    if (s->cur_x < s->xe) {
        s->cur_x++;
    } else {
        s->cur_x = s->xs;
        if (s->cur_y < s->ye) {
            s->cur_y++;
        } else {
            s->cur_y = s->ys;
        }
    }
}

void st7789_spi_byte(St7789State *s, bool dc_data, uint8_t byte) {
    if (!s) {
        return;
    }
    if (!dc_data) {
        s->current_cmd = byte;
        s->param_idx = 0;
        s->hi_byte_buffered = false;
        switch (byte) {
            case 0x01: /* SWRESET */
                st7789_reset(s);
                break;
            case 0x10: /* SLPIN */
                s->sleeping = true;
                break;
            case 0x11: /* SLPOUT */
                s->sleeping = false;
                break;
            case 0x20: /* INVOFF */
                s->inverted = false;
                break;
            case 0x21: /* INVON */
                s->inverted = true;
                break;
            case 0x28: /* DISPOFF */
                s->display_on = false;
                break;
            case 0x29: /* DISPON */
                s->display_on = true;
                break;
            case 0x2C: /* RAMWR */
                s->cur_x = s->xs;
                s->cur_y = s->ys;
                break;
            default:
                break;
        }
        return;
    }

    switch (s->current_cmd) {
        case 0x2A: /* CASET */
            if (s->param_idx < 4) {
                s->param_buf[s->param_idx++] = byte;
                if (s->param_idx == 4) {
                    s->xs = (uint16_t)(((uint16_t)s->param_buf[0] << 8) | s->param_buf[1]);
                    s->xe = (uint16_t)(((uint16_t)s->param_buf[2] << 8) | s->param_buf[3]);
                    s->cur_x = s->xs;
                }
            }
            break;
        case 0x2B: /* RASET */
            if (s->param_idx < 4) {
                s->param_buf[s->param_idx++] = byte;
                if (s->param_idx == 4) {
                    s->ys = (uint16_t)(((uint16_t)s->param_buf[0] << 8) | s->param_buf[1]);
                    s->ye = (uint16_t)(((uint16_t)s->param_buf[2] << 8) | s->param_buf[3]);
                    s->cur_y = s->ys;
                }
            }
            break;
        case 0x2C: /* RAMWR */
        case 0x3C: /* RAMWRC */
            if (!s->hi_byte_buffered) {
                s->hi_byte = byte;
                s->hi_byte_buffered = true;
            } else {
                uint16_t rgb565 = (uint16_t)(((uint16_t)s->hi_byte << 8) | byte);
                s->hi_byte_buffered = false;
                st7789_plot_pixel(s, rgb565);
            }
            break;
        case 0x36: /* MADCTL */
            if (s->param_idx == 0) {
                s->madctl = byte;
                s->param_idx = 1;
            }
            break;
        default:
            break;
    }
}
