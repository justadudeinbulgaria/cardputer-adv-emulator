#pragma once
#include <stdbool.h>
#include <stdint.h>
#define TUSB_DESC_HID_REPORT 0x22
#define HID_USAGE_PAGE_DESKTOP 0x01
#define HID_USAGE_DESKTOP_KEYBOARD 0x06
#define HID_USAGE_DESKTOP_MOUSE 0x02
#define TUD_HID_REPORT_DESC_KEYBOARD(...) 0x00
#define TUD_HID_REPORT_DESC_MOUSE(...) 0x00
#define TUD_HID_REPORT_DESC_CONSUMER(...) 0x00
#define CFG_TUD_HID 1
#define CFG_TUD_HID_EP_BUFSIZE 64
static inline bool tud_mounted(void) { return false; }
static inline bool tud_ready(void) { return false; }
static inline bool tud_suspended(void) { return false; }
static inline bool tud_remote_wakeup(void) { return false; }
static inline bool tud_hid_n_ready(uint8_t itf) { (void)itf; return true; }
static inline bool tud_hid_ready(void) { return true; }
static inline bool tud_hid_n_report(uint8_t itf, uint8_t report_id, const void *report, uint16_t len) { (void)itf;(void)report_id;(void)report;(void)len; return true; }
static inline bool tud_hid_report(uint8_t report_id, const void *report, uint16_t len) { (void)report_id;(void)report;(void)len; return true; }
