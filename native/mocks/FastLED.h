#pragma once
#include "Arduino.h"
#include "native_hal.h"
struct CRGB {
    union {
        struct {
            union { uint8_t r; uint8_t red; };
            union { uint8_t g; uint8_t green; };
            union { uint8_t b; uint8_t blue; };
        };
        uint8_t raw[3];
    };
    constexpr CRGB() : r(0), g(0), b(0) {}
    constexpr CRGB(uint8_t ir, uint8_t ig, uint8_t ib) : r(ir), g(ig), b(ib) {}
    constexpr CRGB(uint32_t colorcode) : r((uint8_t)((colorcode >> 16) & 0xFF)), g((uint8_t)((colorcode >> 8) & 0xFF)), b((uint8_t)(colorcode & 0xFF)) {}
    constexpr uint32_t as_uint32() const { return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b; }
    constexpr bool operator==(const CRGB &rhs) const { return r == rhs.r && g == rhs.g && b == rhs.b; }
    constexpr bool operator!=(const CRGB &rhs) const { return !(*this == rhs); }
    friend constexpr bool operator==(uint32_t lhs, const CRGB &rhs) { return (lhs & 0xFFFFFFu) == rhs.as_uint32(); }
    friend constexpr bool operator==(const CRGB &lhs, uint32_t rhs) { return lhs.as_uint32() == (rhs & 0xFFFFFFu); }
    friend constexpr bool operator!=(uint32_t lhs, const CRGB &rhs) { return !(lhs == rhs); }
    friend constexpr bool operator!=(const CRGB &lhs, uint32_t rhs) { return !(lhs == rhs); }
    enum HTMLColorCode : uint32_t {
        Black = 0x000000, Red = 0xFF0000, OrangeRed = 0xFF4500, Orange = 0xFFA500,
        Yellow = 0xFFFF00, Green = 0x008000, LawnGreen = 0x7CFC00, Lime = 0x00FF00,
        Cyan = 0x00FFFF, Blue = 0x0000FF, Purple = 0x800080, Magenta = 0xFF00FF,
        DeepPink = 0xFF1493, Pink = 0xFFC0CB, White = 0xFFFFFF
    };
};
static inline void fill_solid(struct CRGB *targetArray, int numToFill, const struct CRGB &color) {
    for (int i = 0; i < numToFill; ++i) targetArray[i] = color;
}
enum EOrder { RGB = 0, GRB = 1, BGR = 2 };
#define SK6812 1
#define WS2812 2
#define WS2812B 3
#define NEOPIXEL 4
class CLEDController {};
class CFastLED {
private: CRGB *_leds = nullptr; int _n = 0; uint8_t _bright = 255;
public:
    template<int CHIPSET, uint8_t PIN, EOrder ORDER = GRB> CLEDController &addLeds(CRGB *data, int nLedsOrOffset, int nLedsIfOffset = 0) {
        static CLEDController ctrl; _leds = data; _n = nLedsIfOffset > 0 ? nLedsIfOffset : nLedsOrOffset; return ctrl;
    }
    template<template<uint8_t, EOrder> class CHIPSET, uint8_t PIN, EOrder ORDER = GRB> CLEDController &addLeds(CRGB *data, int n) {
        static CLEDController ctrl; _leds = data; _n = n; return ctrl;
    }
    void setBrightness(uint8_t scale) { _bright = scale; }
    uint8_t getBrightness() const { return _bright; }
    void clear(bool writeData = false) { if (_leds && _n > 0) _leds[0] = CRGB(0,0,0); if (writeData) show(); }
    void show() { if (_leds && _n > 0) { if (auto *s = native_hal_get_shm()) s->rgb_led_color = ((uint32_t)_leds[0].r << 16) | ((uint32_t)_leds[0].g << 8) | _leds[0].b; } }
};
extern CFastLED FastLED;
