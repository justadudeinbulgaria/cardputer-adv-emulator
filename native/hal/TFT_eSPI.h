#ifndef BRUCEMOD_TFT_ESPI_H
#define BRUCEMOD_TFT_ESPI_H

#include "Arduino.h"
#include "SPI.h"
#include <vector>

#ifndef TFT_WIDTH
#define TFT_WIDTH 135
#endif
#ifndef TFT_HEIGHT
#define TFT_HEIGHT 240
#endif

/* Standard RGB565 colors matching TFT_eSPI */
#define TFT_BLACK       0x0000
#define TFT_NAVY        0x000F
#define TFT_DARKGREEN   0x03E0
#define TFT_DARKCYAN    0x03EF
#define TFT_MAROON      0x7800
#define TFT_PURPLE      0x780F
#define TFT_OLIVE       0x7BE0
#define TFT_LIGHTGREY   0xD69A
#define TFT_DARKGREY    0x7BEF
#define TFT_BLUE        0x001F
#define TFT_GREEN       0x07E0
#define TFT_CYAN        0x07FF
#define TFT_RED         0xF800
#define TFT_MAGENTA     0xF81F
#define TFT_YELLOW      0xFFE0
#define TFT_WHITE       0xFFFF
#define TFT_ORANGE      0xFDA0
#define TFT_GREENYELLOW 0xB7E0
#define TFT_PINK        0xFE19
#define TFT_BROWN       0x9A60
#define TFT_GOLD        0xFEA0
#define TFT_SILVER      0xC618
#define TFT_SKYBLUE     0x867D
#define TFT_VIOLET      0x915C
#define TFT_TRANSPARENT 0x0120

/* Text alignment datums */
#define TL_DATUM 0
#define TC_DATUM 1
#define TR_DATUM 2
#define ML_DATUM 3
#define CL_DATUM 3
#define MC_DATUM 4
#define CC_DATUM 4
#define MR_DATUM 5
#define CR_DATUM 5
#define BL_DATUM 6
#define BC_DATUM 7
#define BR_DATUM 8
#define L_BASELINE  9
#define C_BASELINE 10
#define R_BASELINE 11

class TFT_eSPI : public Print {
protected:
    int16_t _init_w = TFT_WIDTH;
    int16_t _init_h = TFT_HEIGHT;
    int16_t _w = TFT_HEIGHT;
    int16_t _h = TFT_WIDTH;
    uint8_t _rotation = 1;
    bool _swapBytes = false;
    bool _inverted = false;
    bool _is_sprite = false;
    std::vector<uint16_t> _local_buf;

    virtual uint16_t *targetBuffer();
    void touchSeq();

public:
    int32_t cursor_x = 0;
    int32_t cursor_y = 0;
    uint32_t textcolor = TFT_WHITE;
    uint32_t textbgcolor = TFT_BLACK;
    uint8_t textsize = 1;
    uint8_t textfont = 1;
    uint8_t textdatum = TL_DATUM;
    bool textwrapX = true;
    bool textwrapY = false;

    explicit TFT_eSPI(int16_t w = TFT_WIDTH, int16_t h = TFT_HEIGHT);
    ~TFT_eSPI() override = default;

    void init(uint8_t tc = 0);
    void begin(uint8_t tc = 0) { init(tc); }
    void setRotation(uint8_t m);
    uint8_t getRotation() const { return _rotation; }
    int16_t width() const { return _w; }
    int16_t height() const { return _h; }

    void invertDisplay(bool i) { _inverted = i; }
    void sleep(bool s) { (void)s; }
    void writecommand(uint8_t c) { (void)c; }
    void writedata(uint8_t d) { (void)d; }
    SPIClass &getSPIinstance() { return SPI; }

    void setSwapBytes(bool swap) { _swapBytes = swap; }
    bool getSwapBytes() const { return _swapBytes; }

    uint16_t color565(uint8_t r, uint8_t g, uint8_t b) const {
        return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
    }
    uint16_t alphaBlend(uint8_t alpha, uint16_t fgc, uint16_t bgc) const;

    void drawPixel(int32_t x, int32_t y, uint32_t color);
    uint16_t readPixel(int32_t x, int32_t y);
    void fillScreen(uint32_t color);
    void fillRect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color);
    void drawRect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color);
    void drawFastHLine(int32_t x, int32_t y, int32_t w, uint32_t color);
    void drawFastVLine(int32_t x, int32_t y, int32_t h, uint32_t color);
    void drawLine(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t color);
    void drawWideLine(float ax, float ay, float bx, float by, float wd, uint32_t fg_color, uint32_t bg_color = 0x00FFFFFF);
    void drawRoundRect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t color);
    void fillRoundRect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint32_t color);
    void drawCircle(int32_t x0, int32_t y0, int32_t r, uint32_t color);
    void fillCircle(int32_t x0, int32_t y0, int32_t r, uint32_t color);
    void drawEllipse(int16_t x0, int16_t y0, int32_t rx, int32_t ry, uint16_t color);
    void fillEllipse(int16_t x0, int16_t y0, int32_t rx, int32_t ry, uint16_t color);
    void drawTriangle(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint32_t color);
    void fillTriangle(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint32_t color);
    void drawArc(
        int32_t x, int32_t y, int32_t r, int32_t ir, uint32_t startAngle, uint32_t endAngle,
        uint32_t fg_color, uint32_t bg_color, bool smoothArc = true
    );
    void fillRectHGradient(int16_t x, int16_t y, int16_t w, int16_t h, uint32_t color1, uint32_t color2);
    void fillRectVGradient(int16_t x, int16_t y, int16_t w, int16_t h, uint32_t color1, uint32_t color2);

    void drawXBitmap(int16_t x, int16_t y, const uint8_t *bitmap, int16_t w, int16_t h, uint16_t color);
    void drawXBitmap(int16_t x, int16_t y, const uint8_t *bitmap, int16_t w, int16_t h, uint16_t fgcolor, uint16_t bgcolor);
    void drawBitmap(int16_t x, int16_t y, const uint8_t *bitmap, int16_t w, int16_t h, uint16_t fgcolor);
    void drawBitmap(int16_t x, int16_t y, const uint8_t *bitmap, int16_t w, int16_t h, uint16_t fgcolor, uint16_t bgcolor);
    void pushImage(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t *data);
    void pushImage(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t *data);
    void pushImage(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t *data, uint16_t transparent);
    void pushImage(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t *data, uint16_t transparent);
    void pushImage(int32_t x, int32_t y, int32_t w, int32_t h, uint8_t *data, bool bpp8 = true, uint16_t *cmap = nullptr);
    void pushImage(int32_t x, int32_t y, int32_t w, int32_t h, const uint8_t *data, bool bpp8 = true, uint16_t *cmap = nullptr);

    void setCursor(int16_t x, int16_t y);
    void setCursor(int16_t x, int16_t y, uint8_t font);
    int16_t getCursorX() const { return (int16_t)cursor_x; }
    int16_t getCursorY() const { return (int16_t)cursor_y; }
    void setTextColor(uint16_t fg);
    void setTextColor(uint16_t fg, uint16_t bg, bool bgfill = false);
    void setTextSize(uint8_t size);
    void setTextFont(uint8_t font);
    void setTextDatum(uint8_t datum) { textdatum = datum; }
    uint8_t getTextDatum() const { return textdatum; }
    void setTextWrap(bool wrapX, bool wrapY = false) {
        textwrapX = wrapX;
        textwrapY = wrapY;
    }

    int16_t fontHeight(int16_t font = -1) const;
    int16_t textWidth(const char *string, uint8_t font = 0) const;
    int16_t textWidth(const String &string, uint8_t font = 0) const { return textWidth(string.c_str(), font); }

    int16_t drawChar(uint16_t uniCode, int32_t x, int32_t y, uint8_t font);
    void drawChar(int32_t x, int32_t y, uint16_t c, uint32_t color, uint32_t bg, uint8_t size);
    int16_t drawString(const char *string, int32_t x, int32_t y, uint8_t font);
    int16_t drawString(const char *string, int32_t x, int32_t y) { return drawString(string, x, y, textfont); }
    int16_t drawString(const String &string, int32_t x, int32_t y, uint8_t font) {
        return drawString(string.c_str(), x, y, font);
    }
    int16_t drawString(const String &string, int32_t x, int32_t y) { return drawString(string.c_str(), x, y, textfont); }
    int16_t drawCentreString(const char *string, int32_t x, int32_t y, uint8_t font);
    int16_t drawCentreString(const String &string, int32_t x, int32_t y, uint8_t font) {
        return drawCentreString(string.c_str(), x, y, font);
    }
    int16_t drawRightString(const char *string, int32_t x, int32_t y, uint8_t font);
    int16_t drawRightString(const String &string, int32_t x, int32_t y, uint8_t font) {
        return drawRightString(string.c_str(), x, y, font);
    }

    size_t write(uint8_t utf8) override;
    size_t write(const uint8_t *buffer, size_t size) override;
    void flushPrintAccum();

    void startWrite() {}
    void endWrite() {}
    void setAddrWindow(int32_t xs, int32_t ys, int32_t w, int32_t h);
    void pushColor(uint16_t color);
    void pushColors(uint16_t *data, uint32_t len, bool swap = true);
    void readRect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t *data);

    /* Touch stubs in case TOUCH_CS is defined */
    uint8_t getTouch(uint16_t *x, uint16_t *y, uint16_t threshold = 600) {
        (void)x; (void)y; (void)threshold;
        return 0;
    }
    uint8_t getTouchRaw(uint16_t *x, uint16_t *y) { (void)x; (void)y; return 0; }
    void calibrateTouch(uint16_t *parameters, uint32_t color_fg, uint32_t color_bg, uint8_t size) {
        (void)parameters; (void)color_fg; (void)color_bg; (void)size;
    }
    void setTouch(uint16_t *parameters) { (void)parameters; }

private:
    int32_t _win_x = 0, _win_y = 0, _win_w = 0, _win_h = 0, _win_cx = 0, _win_cy = 0;
    std::string _print_line_accum;
};

class TFT_eSprite : public TFT_eSPI {
private:
    TFT_eSPI *_parent = nullptr;
    uint8_t _bpp = 16;
    bool _created = false;

protected:
    uint16_t *targetBuffer() override;

public:
    explicit TFT_eSprite(TFT_eSPI *tft = nullptr);
    ~TFT_eSprite() override;

    void *createSprite(int16_t width, int16_t height, uint8_t frames = 1);
    void deleteSprite();
    bool created() const { return _created; }
    void *getPointer() { return _created ? _local_buf.data() : nullptr; }
    void setColorDepth(int8_t b);
    void fillSprite(uint32_t color) { fillScreen(color); }

    void pushSprite(int32_t x, int32_t y);
    void pushSprite(int32_t x, int32_t y, uint16_t transparent);
    bool pushToSprite(TFT_eSprite *dspr, int32_t x, int32_t y);
    bool pushToSprite(TFT_eSprite *dspr, int32_t x, int32_t y, uint16_t transparent);
};

#endif /* BRUCEMOD_TFT_ESPI_H */
