#pragma once
#include "Bad_Usb_Lib.h"
class USBHIDKeyboard : public HIDInterface {
public:
    void begin(const uint8_t *layout = KeyboardLayout_en_US) override { (void)layout; }
    void end() override {}
};
