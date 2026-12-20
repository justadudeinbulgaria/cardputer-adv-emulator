#include "TFT_eSPI.h"
#include "heap_tracker.h"
#include "native_hal.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>

namespace {
std::mutex g_print_accum_mtx;
TFT_eSPI *g_active_tft = nullptr;
unsigned long g_last_print_write_ms = 0;
} // namespace

extern "C" void native_hal_flush_tft_text_if_idle(void) {
    std::lock_guard<std::mutex> lk(g_print_accum_mtx);
    if (!g_active_tft) return;
    if (millis() - g_last_print_write_ms >= 25) {
        g_active_tft->flushPrintAccum();
    }
}

namespace {

/* Compact standard 5x7 ASCII font (0x20..0x7E), 5 columns per char, LSB = top row */
static const uint8_t kFont5x7[95][5] = {
    {0x00, 0x00, 0x00, 0x00, 0x00}, // ' '
    {0x00, 0x00, 0x5F, 0x00, 0x00}, // '!'
    {0x00, 0x07, 0x00, 0x07, 0x00}, // '"'
    {0x14, 0x7F, 0x14, 0x7F, 0x14}, // '#'
    {0x24, 0x2A, 0x7F, 0x2A, 0x12}, // '$'
    {0x23, 0x13, 0x08, 0x64, 0x62}, // '%'
    {0x36, 0x49, 0x55, 0x22, 0x50}, // '&'
    {0x00, 0x05, 0x03, 0x00, 0x00}, // '''
    {0x00, 0x1C, 0x22, 0x41, 0x00}, // '('
    {0x00, 0x41, 0x22, 0x1C, 0x00}, // ')'
    {0x14, 0x08, 0x3E, 0x08, 0x14}, // '*'
    {0x08, 0x08, 0x3E, 0x08, 0x08}, // '+'
    {0x00, 0x50, 0x30, 0x00, 0x00}, // ','
    {0x08, 0x08, 0x08, 0x08, 0x08}, // '-'
    {0x00, 0x60, 0x60, 0x00, 0x00}, // '.'
    {0x20, 0x10, 0x08, 0x04, 0x02}, // '/'
    {0x3E, 0x51, 0x49, 0x45, 0x3E}, // '0'
    {0x00, 0x42, 0x7F, 0x40, 0x00}, // '1'
    {0x42, 0x61, 0x51, 0x49, 0x46}, // '2'
    {0x21, 0x41, 0x45, 0x4B, 0x31}, // '3'
    {0x18, 0x14, 0x12, 0x7F, 0x10}, // '4'
    {0x27, 0x45, 0x45, 0x45, 0x39}, // '5'
    {0x3C, 0x4A, 0x49, 0x49, 0x30}, // '6'
    {0x01, 0x71, 0x09, 0x05, 0x03}, // '7'
    {0x36, 0x49, 0x49, 0x49, 0x36}, // '8'
    {0x06, 0x49, 0x49, 0x29, 0x1E}, // '9'
    {0x00, 0x36, 0x36, 0x00, 0x00}, // ':'
    {0x00, 0x56, 0x36, 0x00, 0x00}, // ';'
    {0x08, 0x14, 0x22, 0x41, 0x00}, // '<'
    {0x14, 0x14, 0x14, 0x14, 0x14}, // '='
    {0x00, 0x41, 0x22, 0x14, 0x08}, // '>'
    {0x02, 0x01, 0x51, 0x09, 0x06}, // '?'
    {0x32, 0x49, 0x79, 0x41, 0x3E}, // '@'
    {0x7E, 0x11, 0x11, 0x11, 0x7E}, // 'A'
    {0x7F, 0x49, 0x49, 0x49, 0x36}, // 'B'
    {0x3E, 0x41, 0x41, 0x41, 0x22}, // 'C'
    {0x7F, 0x41, 0x41, 0x22, 0x1C}, // 'D'
    {0x7F, 0x49, 0x49, 0x49, 0x41}, // 'E'
    {0x7F, 0x09, 0x09, 0x09, 0x01}, // 'F'
    {0x3E, 0x41, 0x49, 0x49, 0x7A}, // 'G'
    {0x7F, 0x08, 0x08, 0x08, 0x7F}, // 'H'
    {0x00, 0x41, 0x7F, 0x41, 0x00}, // 'I'
    {0x20, 0x40, 0x41, 0x3F, 0x01}, // 'J'
    {0x7F, 0x08, 0x14, 0x22, 0x41}, // 'K'
    {0x7F, 0x40, 0x40, 0x40, 0x40}, // 'L'
    {0x7F, 0x02, 0x0C, 0x02, 0x7F}, // 'M'
    {0x7F, 0x04, 0x08, 0x10, 0x7F}, // 'N'
    {0x3E, 0x41, 0x41, 0x41, 0x3E}, // 'O'
    {0x7F, 0x09, 0x09, 0x09, 0x06}, // 'P'
    {0x3E, 0x41, 0x51, 0x21, 0x5E}, // 'Q'
    {0x7F, 0x09, 0x19, 0x29, 0x46}, // 'R'
    {0x46, 0x49, 0x49, 0x49, 0x31}, // 'S'
    {0x01, 0x01, 0x7F, 0x01, 0x01}, // 'T'
    {0x3F, 0x40, 0x40, 0x40, 0x3F}, // 'U'
    {0x1F, 0x20, 0x40, 0x20, 0x1F}, // 'V'
    {0x3F, 0x40, 0x38, 0x40, 0x3F}, // 'W'
    {0x63, 0x14, 0x08, 0x14, 0x63}, // 'X'
    {0x07, 0x08, 0x70, 0x08, 0x07}, // 'Y'
    {0x61, 0x51, 0x49, 0x45, 0x43}, // 'Z'
    {0x00, 0x7F, 0x41, 0x41, 0x00}, // '['
    {0x02, 0x04, 0x08, 0x10, 0x20}, // '\'
    {0x00, 0x41, 0x41, 0x7F, 0x00}, // ']'
    {0x04, 0x02, 0x01, 0x02, 0x04}, // '^'
    {0x40, 0x40, 0x40, 0x40, 0x40}, // '_'
    {0x00, 0x01, 0x02, 0x04, 0x00}, // '`'
    {0x20, 0x54, 0x54, 0x54, 0x78}, // 'a'
    {0x7F, 0x48, 0x44, 0x44, 0x38}, // 'b'
    {0x38, 0x44, 0x44, 0x44, 0x20}, // 'c'
    {0x38, 0x44, 0x44, 0x48, 0x7F}, // 'd'
    {0x38, 0x54, 0x54, 0x54, 0x18}, // 'e'
    {0x08, 0x7E, 0x09, 0x01, 0x02}, // 'f'
    {0x0C, 0x52, 0x52, 0x52, 0x3E}, // 'g'
    {0x7F, 0x08, 0x04, 0x04, 0x78}, // 'h'
    {0x00, 0x44, 0x7D, 0x40, 0x00}, // 'i'
    {0x20, 0x40, 0x44, 0x3D, 0x00}, // 'j'
    {0x7F, 0x10, 0x28, 0x44, 0x00}, // 'k'
    {0x00, 0x41, 0x7F, 0x40, 0x00}, // 'l'
    {0x7C, 0x04, 0x18, 0x04, 0x78}, // 'm'
    {0x7C, 0x08, 0x04, 0x04, 0x78}, // 'n'
    {0x38, 0x44, 0x44, 0x44, 0x38}, // 'o'
    {0x7C, 0x14, 0x14, 0x14, 0x08}, // 'p'
    {0x08, 0x14, 0x14, 0x18, 0x7C}, // 'q'
    {0x7C, 0x08, 0x04, 0x04, 0x08}, // 'r'
    {0x48, 0x54, 0x54, 0x54, 0x20}, // 's'
    {0x04, 0x3F, 0x44, 0x40, 0x20}, // 't'
    {0x3C, 0x40, 0x40, 0x20, 0x7C}, // 'u'
    {0x1C, 0x20, 0x40, 0x20, 0x1C}, // 'v'
    {0x3C, 0x40, 0x30, 0x40, 0x3C}, // 'w'
    {0x44, 0x28, 0x10, 0x28, 0x44}, // 'x'
    {0x0C, 0x50, 0x50, 0x50, 0x3C}, // 'y'
    {0x44, 0x64, 0x54, 0x4C, 0x44}, // 'z'
    {0x00, 0x08, 0x36, 0x41, 0x00}, // '{'
    {0x00, 0x00, 0x7F, 0x00, 0x00}, // '|'
    {0x00, 0x41, 0x36, 0x08, 0x00}, // '}'
    {0x10, 0x08, 0x08, 0x10, 0x08}, // '~'
};

static inline uint16_t maybe_swap16(uint16_t v, bool sw) {
    return sw ? (uint16_t)((v >> 8) | (v << 8)) : v;
}

static int font_scale_factor(uint8_t font) {
    if (font <= 1) return 1;
    if (font == 2) return 2;
    if (font <= 4) return 3;
    return 4;
}

} // namespace

TFT_eSPI::TFT_eSPI(int16_t w, int16_t h) : _init_w(w), _init_h(h) {
    setRotation(1);
}

uint16_t *TFT_eSPI::targetBuffer() {
    CardputerShm *shm = native_hal_get_shm();
    if (shm) return shm->fb_rgb565;
    if (_local_buf.size() < CARDPUTER_FB_PIXELS) _local_buf.resize(CARDPUTER_FB_PIXELS, 0);
    return _local_buf.data();
}

void TFT_eSPI::touchSeq() {
    if (!_is_sprite) {
        if (CardputerShm *shm = native_hal_get_shm()) {
            __atomic_fetch_add(&shm->frame_seq, 1u, __ATOMIC_RELEASE);
        }
    }
}

void TFT_eSPI::init(uint8_t tc) {
    (void)tc;
    setRotation(_rotation);
}

void TFT_eSPI::setRotation(uint8_t m) {
    _rotation = m & 3;
    if (_is_sprite) return;
    if (_rotation == 1 || _rotation == 3) {
        _w = _init_h;
        _h = _init_w;
    } else {
        _w = _init_w;
        _h = _init_h;
    }
}

uint16_t TFT_eSPI::alphaBlend(uint8_t alpha, uint16_t fgc, uint16_t bgc) const {
    uint32_t r1 = (fgc >> 11) & 0x1F, g1 = (fgc >> 5) & 0x3F, b1 = fgc & 0x1F;
    uint32_t r2 = (bgc >> 11) & 0x1F, g2 = (bgc >> 5) & 0x3F, b2 = bgc & 0x1F;
    uint32_t r = (r1 * alpha + r2 * (255 - alpha)) / 255;
    uint32_t g = (g1 * alpha + g2 * (255 - alpha)) / 255;
    uint32_t b = (b1 * alpha + b2 * (255 - alpha)) / 255;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

void TFT_eSPI::drawPixel(int32_t x, int32_t y, uint32_t color) {
    uint16_t *fb = targetBuffer();
    if (!fb) return;
    if (x < 0 || y < 0 || x >= _w || y >= _h) return;
    if (!_is_sprite && ((size_t)y * (size_t)_w + (size_t)x) >= CARDPUTER_FB_PIXELS) return;
    fb[(size_t)y * (size_t)_w + (size_t)x] = (uint16_t)color;
    touchSeq();
}

uint16_t TFT_eSPI::readPixel(int32_t x, int32_t y) {
    uint16_t *fb = targetBuffer();
    if (!fb || x < 0 || y < 0 || x >= _w || y >= _h) return 0;
    return fb[(size_t)y * (size_t)_w + (size_t)x];
}

void TFT_eSPI::readRect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t *data) {
    if (!data || w <= 0 || h <= 0) return;
    size_t idx = 0;
    for (int32_t dy = 0; dy < h; ++dy) {
        for (int32_t dx = 0; dx < w; ++dx) {
            data[idx++] = readPixel(x + dx, y + dy);
        }
    }
}

void TFT_eSPI::fillScreen(uint32_t color) {
    {
        std::lock_guard<std::mutex> lk(g_print_accum_mtx);
        flushPrintAccum();
    }
    if (!_is_sprite) native_hal_record_clear();
    fillRect(0, 0, _w, _h, color);
}

void TFT_eSPI::fillRect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color) {
    uint16_t *fb = targetBuffer();
    if (!fb || w <= 0 || h <= 0) return;
    int32_t x0 = std::max<int32_t>(0, x);
    int32_t y0 = std::max<int32_t>(0, y);
    int32_t x1 = std::min<int32_t>(_w, x + w);
    int32_t y1 = std::min<int32_t>(_h, y + h);
    if (x0 >= x1 || y0 >= y1) return;
    uint16_t c16 = (uint16_t)color;
    for (int32_t py = y0; py < y1; ++py) {
        uint16_t *row = fb + (size_t)py * (size_t)_w;
        for (int32_t px = x0; px < x1; ++px) {
            row[px] = c16;
        }
    }
    touchSeq();
}

void TFT_eSPI::drawFastHLine(int32_t x, int32_t y, int32_t w, uint32_t color) {
    fillRect(x, y, w, 1, color);
}

void TFT_eSPI::drawFastVLine(int32_t x, int32_t y, int32_t h, uint32_t color) {
    fillRect(x, y, 1, h, color);
}

void TFT_eSPI::drawRect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color) {
    if (w <= 0 || h <= 0) return;
    drawFastHLine(x, y, w, color);
    drawFastHLine(x, y + h - 1, w, color);
    drawFastVLine(x, y, h, color);
    drawFastVLine(x + w - 1, y, h, color);
}

void TFT_eSPI::drawLine(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t color) {
    int32_t dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int32_t dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int32_t err = dx + dy;
    while (true) {
        drawPixel(x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        int32_t e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void TFT_eSPI::drawWideLine(float ax, float ay, float bx, float by, float wd, uint32_t fg_color, uint32_t bg_color) {
    (void)bg_color;
    int r = std::max(0, (int)(wd / 2.0f));
    for (int ox = -r; ox <= r; ++ox) {
        for (int oy = -r; oy <= r; ++oy) {
            drawLine((int32_t)ax + ox, (int32_t)ay + oy, (int32_t)bx + ox, (int32_t)by + oy, fg_color);
        }
    }
}

void TFT_eSPI::drawRoundRect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t color) {
    (void)r;
    drawRect(x, y, w, h, color);
}

void TFT_eSPI::fillRoundRect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t color) {
    (void)r;
    fillRect(x, y, w, h, color);
}

void TFT_eSPI::drawCircle(int32_t x0, int32_t y0, int32_t r, uint32_t color) {
    int32_t x = r, y = 0, err = 0;
    while (x >= y) {
        drawPixel(x0 + x, y0 + y, color);
        drawPixel(x0 + y, y0 + x, color);
        drawPixel(x0 - y, y0 + x, color);
        drawPixel(x0 - x, y0 + y, color);
        drawPixel(x0 - x, y0 - y, color);
        drawPixel(x0 - y, y0 - x, color);
        drawPixel(x0 + y, y0 - x, color);
        drawPixel(x0 + x, y0 - y, color);
        y++;
        if (err <= 0) err += 2 * y + 1;
        if (err > 0) { x--; err -= 2 * x + 1; }
    }
}

void TFT_eSPI::fillCircle(int32_t x0, int32_t y0, int32_t r, uint32_t color) {
    for (int32_t dy = -r; dy <= r; ++dy) {
        int32_t dx = (int32_t)std::sqrt((double)(r * r - dy * dy));
        drawFastHLine(x0 - dx, y0 + dy, 2 * dx + 1, color);
    }
}

void TFT_eSPI::drawEllipse(int16_t x0, int16_t y0, int32_t rx, int32_t ry, uint16_t color) {
    if (rx <= 0 || ry <= 0) return;
    for (int deg = 0; deg < 360; deg += 3) {
        double rad = deg * DEG_TO_RAD;
        drawPixel(x0 + (int32_t)(rx * std::cos(rad)), y0 + (int32_t)(ry * std::sin(rad)), color);
    }
}

void TFT_eSPI::fillEllipse(int16_t x0, int16_t y0, int32_t rx, int32_t ry, uint16_t color) {
    if (rx <= 0 || ry <= 0) return;
    for (int32_t dy = -ry; dy <= ry; ++dy) {
        double t = 1.0 - ((double)(dy * dy) / (double)(ry * ry));
        if (t < 0.0) continue;
        int32_t dx = (int32_t)(rx * std::sqrt(t));
        drawFastHLine(x0 - dx, y0 + dy, 2 * dx + 1, color);
    }
}

void TFT_eSPI::drawTriangle(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint32_t color) {
    drawLine(x0, y0, x1, y1, color);
    drawLine(x1, y1, x2, y2, color);
    drawLine(x2, y2, x0, y0, color);
}

void TFT_eSPI::fillTriangle(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint32_t color) {
    int32_t minX = std::min({x0, x1, x2}), maxX = std::max({x0, x1, x2});
    int32_t minY = std::min({y0, y1, y2}), maxY = std::max({y0, y1, y2});
    auto edge = [](int32_t ax, int32_t ay, int32_t bx, int32_t by, int32_t px, int32_t py) {
        return (px - ax) * (by - ay) - (py - ay) * (bx - ax);
    };
    int32_t area = edge(x0, y0, x1, y1, x2, y2);
    if (area == 0) {
        drawTriangle(x0, y0, x1, y1, x2, y2, color);
        return;
    }
    for (int32_t py = std::max<int32_t>(0, minY); py <= std::min<int32_t>(_h - 1, maxY); ++py) {
        for (int32_t px = std::max<int32_t>(0, minX); px <= std::min<int32_t>(_w - 1, maxX); ++px) {
            int32_t w0 = edge(x1, y1, x2, y2, px, py);
            int32_t w1 = edge(x2, y2, x0, y0, px, py);
            int32_t w2 = edge(x0, y0, x1, y1, px, py);
            if ((area > 0 && w0 >= 0 && w1 >= 0 && w2 >= 0) || (area < 0 && w0 <= 0 && w1 <= 0 && w2 <= 0)) {
                drawPixel(px, py, color);
            }
        }
    }
}

void TFT_eSPI::drawArc(
    int32_t x, int32_t y, int32_t r, int32_t ir, uint32_t startAngle, uint32_t endAngle,
    uint32_t fg_color, uint32_t bg_color, bool smoothArc
) {
    (void)bg_color;
    (void)smoothArc;
    if (endAngle < startAngle) endAngle += 360;
    for (uint32_t a = startAngle; a <= endAngle; a += 2) {
        double rad = (double)a * DEG_TO_RAD;
        for (int32_t rr = ir; rr <= r; ++rr) {
            drawPixel(x + (int32_t)(rr * std::sin(rad)), y - (int32_t)(rr * std::cos(rad)), fg_color);
        }
    }
}

void TFT_eSPI::fillRectHGradient(int16_t x, int16_t y, int16_t w, int16_t h, uint32_t color1, uint32_t color2) {
    if (w <= 0 || h <= 0) return;
    for (int16_t i = 0; i < w; ++i) {
        uint8_t a = (uint8_t)(255 - (i * 255) / std::max<int16_t>(1, w - 1));
        drawFastVLine(x + i, y, h, alphaBlend(a, (uint16_t)color1, (uint16_t)color2));
    }
}

void TFT_eSPI::fillRectVGradient(int16_t x, int16_t y, int16_t w, int16_t h, uint32_t color1, uint32_t color2) {
    if (w <= 0 || h <= 0) return;
    for (int16_t j = 0; j < h; ++j) {
        uint8_t a = (uint8_t)(255 - (j * 255) / std::max<int16_t>(1, h - 1));
        drawFastHLine(x, y + j, w, alphaBlend(a, (uint16_t)color1, (uint16_t)color2));
    }
}

void TFT_eSPI::drawXBitmap(int16_t x, int16_t y, const uint8_t *bitmap, int16_t w, int16_t h, uint16_t color) {
    if (!bitmap) return;
    int16_t byteWidth = (w + 7) / 8;
    for (int16_t j = 0; j < h; ++j) {
        for (int16_t i = 0; i < w; ++i) {
            if (bitmap[j * byteWidth + i / 8] & (1 << (i & 7))) {
                drawPixel(x + i, y + j, color);
            }
        }
    }
}

void TFT_eSPI::drawXBitmap(int16_t x, int16_t y, const uint8_t *bitmap, int16_t w, int16_t h, uint16_t fgcolor, uint16_t bgcolor) {
    fillRect(x, y, w, h, bgcolor);
    drawXBitmap(x, y, bitmap, w, h, fgcolor);
}

void TFT_eSPI::drawBitmap(int16_t x, int16_t y, const uint8_t *bitmap, int16_t w, int16_t h, uint16_t fgcolor) {
    if (!bitmap) return;
    int16_t byteWidth = (w + 7) / 8;
    for (int16_t j = 0; j < h; ++j) {
        for (int16_t i = 0; i < w; ++i) {
            if (bitmap[j * byteWidth + i / 8] & (0x80 >> (i & 7))) {
                drawPixel(x + i, y + j, fgcolor);
            }
        }
    }
}

void TFT_eSPI::drawBitmap(int16_t x, int16_t y, const uint8_t *bitmap, int16_t w, int16_t h, uint16_t fgcolor, uint16_t bgcolor) {
    fillRect(x, y, w, h, bgcolor);
    drawBitmap(x, y, bitmap, w, h, fgcolor);
}

void TFT_eSPI::pushImage(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t *data) {
    if (!data || w <= 0 || h <= 0) return;
    for (int32_t j = 0; j < h; ++j) {
        for (int32_t i = 0; i < w; ++i) {
            drawPixel(x + i, y + j, maybe_swap16(data[j * w + i], _swapBytes));
        }
    }
}

void TFT_eSPI::pushImage(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t *data) {
    pushImage(x, y, w, h, static_cast<const uint16_t *>(data));
}

void TFT_eSPI::pushImage(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t *data, uint16_t transparent) {
    if (!data || w <= 0 || h <= 0) return;
    for (int32_t j = 0; j < h; ++j) {
        for (int32_t i = 0; i < w; ++i) {
            uint16_t px = maybe_swap16(data[j * w + i], _swapBytes);
            if (px != transparent) drawPixel(x + i, y + j, px);
        }
    }
}

void TFT_eSPI::pushImage(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t *data, uint16_t transparent) {
    pushImage(x, y, w, h, static_cast<const uint16_t *>(data), transparent);
}

void TFT_eSPI::pushImage(int32_t x, int32_t y, int32_t w, int32_t h, const uint8_t *data, bool bpp8, uint16_t *cmap) {
    if (!data || w <= 0 || h <= 0) return;
    if (bpp8) {
        for (int32_t j = 0; j < h; ++j) {
            for (int32_t i = 0; i < w; ++i) {
                uint8_t v = data[j * w + i];
                uint16_t c = cmap ? cmap[v] : color565((v & 0xE0), (v & 0x1C) << 3, (v & 0x03) << 6);
                drawPixel(x + i, y + j, c);
            }
        }
    } else {
        drawBitmap((int16_t)x, (int16_t)y, data, (int16_t)w, (int16_t)h, cmap ? cmap[1] : TFT_WHITE, cmap ? cmap[0] : TFT_BLACK);
    }
}

void TFT_eSPI::pushImage(int32_t x, int32_t y, int32_t w, int32_t h, uint8_t *data, bool bpp8, uint16_t *cmap) {
    pushImage(x, y, w, h, static_cast<const uint8_t *>(data), bpp8, cmap);
}

void TFT_eSPI::setCursor(int16_t x, int16_t y) {
    {
        std::lock_guard<std::mutex> lk(g_print_accum_mtx);
        flushPrintAccum();
    }
    cursor_x = x;
    cursor_y = y;
}

void TFT_eSPI::setCursor(int16_t x, int16_t y, uint8_t font) {
    {
        std::lock_guard<std::mutex> lk(g_print_accum_mtx);
        flushPrintAccum();
    }
    cursor_x = x;
    cursor_y = y;
    textfont = font;
}

void TFT_eSPI::setTextColor(uint16_t fg) {
    textcolor = fg;
    textbgcolor = fg;
}

void TFT_eSPI::setTextColor(uint16_t fg, uint16_t bg, bool bgfill) {
    (void)bgfill;
    textcolor = fg;
    textbgcolor = bg;
}

void TFT_eSPI::setTextSize(uint8_t size) {
    textsize = size > 0 ? size : 1;
}

void TFT_eSPI::setTextFont(uint8_t font) {
    textfont = font > 0 ? font : 1;
}

int16_t TFT_eSPI::fontHeight(int16_t font) const {
    uint8_t f = (font > 0) ? (uint8_t)font : textfont;
    return (int16_t)(8 * font_scale_factor(f) * textsize);
}

int16_t TFT_eSPI::textWidth(const char *string, uint8_t font) const {
    if (!string) return 0;
    uint8_t f = (font > 0) ? font : textfont;
    int scale = font_scale_factor(f) * textsize;
    return (int16_t)(strlen(string) * 6 * scale);
}

void TFT_eSPI::drawChar(int32_t x, int32_t y, uint16_t c, uint32_t color, uint32_t bg, uint8_t size) {
    if (c < 0x20 || c > 0x7E) c = '?';
    const uint8_t *glyph = kFont5x7[c - 0x20];
    uint8_t s = size > 0 ? size : 1;
    if (bg != color) {
        fillRect(x, y, 6 * s, 8 * s, bg);
    }
    for (int col = 0; col < 5; ++col) {
        uint8_t bits = glyph[col];
        for (int row = 0; row < 7; ++row) {
            if (bits & (1u << row)) {
                if (s == 1) drawPixel(x + col, y + row, color);
                else fillRect(x + col * s, y + row * s, s, s, color);
            }
        }
    }
}

int16_t TFT_eSPI::drawChar(uint16_t uniCode, int32_t x, int32_t y, uint8_t font) {
    int scale = font_scale_factor(font) * textsize;
    drawChar(x, y, uniCode, textcolor, textbgcolor, (uint8_t)scale);
    return (int16_t)(6 * scale);
}

int16_t TFT_eSPI::drawString(const char *string, int32_t x, int32_t y, uint8_t font) {
    if (!string || !string[0]) return 0;
    uint8_t f = font > 0 ? font : textfont;
    int16_t tw = textWidth(string, f);
    int16_t th = (int16_t)(8 * font_scale_factor(f) * textsize);

    int32_t dx = x;
    int32_t dy = y;
    switch (textdatum) {
        case TC_DATUM: dx -= tw / 2; break;
        case TR_DATUM: dx -= tw; break;
        case ML_DATUM: dy -= th / 2; break;
        case MC_DATUM: dx -= tw / 2; dy -= th / 2; break;
        case MR_DATUM: dx -= tw; dy -= th / 2; break;
        case BL_DATUM:
        case L_BASELINE: dy -= th; break;
        case BC_DATUM:
        case C_BASELINE: dx -= tw / 2; dy -= th; break;
        case BR_DATUM:
        case R_BASELINE: dx -= tw; dy -= th; break;
        default: break;
    }

    native_hal_record_text((int)dx, (int)dy, string);

    int scale = font_scale_factor(f) * textsize;
    int32_t cx = dx;
    for (const char *p = string; *p; ++p) {
        drawChar(cx, dy, (uint8_t)*p, textcolor, textbgcolor, (uint8_t)scale);
        cx += 6 * scale;
    }
    return tw;
}

int16_t TFT_eSPI::drawCentreString(const char *string, int32_t x, int32_t y, uint8_t font) {
    uint8_t prev = textdatum;
    textdatum = TC_DATUM;
    int16_t w = drawString(string, x, y, font);
    textdatum = prev;
    return w;
}

int16_t TFT_eSPI::drawRightString(const char *string, int32_t x, int32_t y, uint8_t font) {
    uint8_t prev = textdatum;
    textdatum = TR_DATUM;
    int16_t w = drawString(string, x, y, font);
    textdatum = prev;
    return w;
}

size_t TFT_eSPI::write(uint8_t utf8) {
    int scale = font_scale_factor(textfont) * textsize;
    if (utf8 == '\r') return 1;
    if (utf8 == '\n') {
        {
            std::lock_guard<std::mutex> lk(g_print_accum_mtx);
            flushPrintAccum();
        }
        cursor_x = 0;
        cursor_y += 8 * scale;
        return 1;
    }
    {
        std::lock_guard<std::mutex> lk(g_print_accum_mtx);
        if (!_is_sprite) {
            g_active_tft = this;
            g_last_print_write_ms = millis();
        }
        _print_line_accum.push_back((char)utf8);
        if (_print_line_accum.size() >= 64) {
            native_hal_record_text((int)cursor_x, (int)cursor_y, _print_line_accum.c_str());
            _print_line_accum.clear();
        }
    }
    if (textwrapX && cursor_x + 6 * scale > _w) {
        cursor_x = 0;
        cursor_y += 8 * scale;
    }
    drawChar(cursor_x, cursor_y, utf8, textcolor, textbgcolor, (uint8_t)scale);
    cursor_x += 6 * scale;
    return 1;
}

size_t TFT_eSPI::write(const uint8_t *buffer, size_t size) {
    if (!buffer || size == 0) return 0;
    size_t n = 0;
    for (size_t i = 0; i < size; ++i) {
        n += write(buffer[i]);
    }
    if (size > 1) {
        std::lock_guard<std::mutex> lk(g_print_accum_mtx);
        flushPrintAccum();
    }
    return n;
}

void TFT_eSPI::flushPrintAccum() {
    if (!_print_line_accum.empty()) {
        native_hal_record_text((int)cursor_x, (int)cursor_y, _print_line_accum.c_str());
        _print_line_accum.clear();
    }
}

void TFT_eSPI::setAddrWindow(int32_t xs, int32_t ys, int32_t w, int32_t h) {
    _win_x = xs;
    _win_y = ys;
    _win_w = w;
    _win_h = h;
    _win_cx = xs;
    _win_cy = ys;
}

void TFT_eSPI::pushColor(uint16_t color) {
    drawPixel(_win_cx, _win_cy, color);
    if (++_win_cx >= _win_x + _win_w) {
        _win_cx = _win_x;
        if (++_win_cy >= _win_y + _win_h) _win_cy = _win_y;
    }
}

void TFT_eSPI::pushColors(uint16_t *data, uint32_t len, bool swap) {
    if (!data) return;
    for (uint32_t i = 0; i < len; ++i) {
        pushColor(maybe_swap16(data[i], swap));
    }
}

/* ---------------- TFT_eSprite ---------------- */

TFT_eSprite::TFT_eSprite(TFT_eSPI *tft) : TFT_eSPI(0, 0), _parent(tft) {
    _is_sprite = true;
    _w = 0;
    _h = 0;
}

TFT_eSprite::~TFT_eSprite() {
    deleteSprite();
}

uint16_t *TFT_eSprite::targetBuffer() {
    return _created ? _local_buf.data() : nullptr;
}

void TFT_eSprite::setColorDepth(int8_t b) {
    _bpp = (b > 0) ? (uint8_t)b : 16;
}

void *TFT_eSprite::createSprite(int16_t width, int16_t height, uint8_t frames) {
    (void)frames;
    deleteSprite();
    if (width <= 0 || height <= 0) return nullptr;
    _w = width;
    _h = height;
    size_t px = (size_t)width * (size_t)height;
    _local_buf.assign(px, 0);
    native_heap_record_alloc(px * sizeof(uint16_t));
    _created = true;
    return _local_buf.data();
}

void TFT_eSprite::deleteSprite() {
    if (_created) {
        native_heap_record_free(_local_buf.size() * sizeof(uint16_t));
        _local_buf.clear();
        _local_buf.shrink_to_fit();
        _w = 0;
        _h = 0;
        _created = false;
    }
}

void TFT_eSprite::pushSprite(int32_t x, int32_t y) {
    if (!_created || !_parent) return;
    bool prev = _parent->getSwapBytes();
    _parent->setSwapBytes(false);
    _parent->pushImage(x, y, _w, _h, _local_buf.data());
    _parent->setSwapBytes(prev);
}

void TFT_eSprite::pushSprite(int32_t x, int32_t y, uint16_t transparent) {
    if (!_created || !_parent) return;
    bool prev = _parent->getSwapBytes();
    _parent->setSwapBytes(false);
    _parent->pushImage(x, y, _w, _h, _local_buf.data(), transparent);
    _parent->setSwapBytes(prev);
}

bool TFT_eSprite::pushToSprite(TFT_eSprite *dspr, int32_t x, int32_t y) {
    if (!_created || !dspr || !dspr->created()) return false;
    bool prev = dspr->getSwapBytes();
    dspr->setSwapBytes(false);
    dspr->pushImage(x, y, _w, _h, _local_buf.data());
    dspr->setSwapBytes(prev);
    return true;
}

bool TFT_eSprite::pushToSprite(TFT_eSprite *dspr, int32_t x, int32_t y, uint16_t transparent) {
    if (!_created || !dspr || !dspr->created()) return false;
    bool prev = dspr->getSwapBytes();
    dspr->setSwapBytes(false);
    dspr->pushImage(x, y, _w, _h, _local_buf.data(), transparent);
    dspr->setSwapBytes(prev);
    return true;
}
