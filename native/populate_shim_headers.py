"""Generate thin forwarding & external-peripheral mock headers for brucemod-cardputer-native."""

from pathlib import Path

ROOT = Path(__file__).resolve().parent
HAL = ROOT / "hal"
MOCKS = ROOT / "mocks"


def write(base: Path, rel: str, content: str) -> None:
    p = base / rel
    p.parent.mkdir(parents=True, exist_ok=True)
    if p.exists() and p.read_text(encoding="utf-8") == content:
        return
    p.write_text(content, encoding="utf-8")


# Remove old mock files that shadowed real libraries
for stale in ("BleKeyboard.h", "PN532Killer.h", "pn532_srix.h"):
    sp = MOCKS / stale
    if sp.exists():
        sp.unlink()

# Core Arduino & ESP-IDF companion headers
write(
    HAL,
    "pgmspace.h",
    "#pragma once\n#include \"Arduino.h\"\n"
    "#ifndef pgm_read_byte_near\n#define pgm_read_byte_near(addr) pgm_read_byte(addr)\n#endif\n"
    "#ifndef pgm_read_word_near\n#define pgm_read_word_near(addr) pgm_read_word(addr)\n#endif\n"
    "#ifndef pgm_read_dword_near\n#define pgm_read_dword_near(addr) pgm_read_dword(addr)\n#endif\n"
    "#ifndef pgm_read_ptr_near\n#define pgm_read_ptr_near(addr) pgm_read_ptr(addr)\n#endif\n",
)
write(HAL, "IPAddress.h", '#pragma once\n#include "Arduino.h"\n')
write(HAL, "Print.h", '#pragma once\n#include "Arduino.h"\n')
write(HAL, "Stream.h", '#pragma once\n#include "Arduino.h"\n#include "pgmspace.h"\n')
write(HAL, "HardwareSerial.h", '#pragma once\n#include "Arduino.h"\n')
write(HAL, "HWCDC.h", '#pragma once\n#include "Arduino.h"\nusing HWCDC = HardwareSerial;\n')
write(HAL, "sdkconfig.h", "#pragma once\n#define CONFIG_BT_ENABLED 1\n#define CONFIG_BT_NIMBLE_ENABLED 1\n")
write(HAL, "hal/gpio_ll.h", '#pragma once\n#include "../driver/gpio.h"\n')
write(
    HAL,
    "soc/io_mux_reg.h",
    "#pragma once\n#include \"../Arduino.h\"\n"
    "#define PIN_FUNC_SELECT(PIN_NAME, FUNC) do {} while(0)\n"
    "#define IO_MUX_GPIO0_REG 0\n"
    "#define GPIO_ENABLE_REG 0\n"
    "#define GPIO_ENABLE1_REG 1\n"
    "#ifndef REG_READ\n#define REG_READ(r) (0U)\n#endif\n"
    "static inline esp_err_t gpio_hold_en(gpio_num_t g) { (void)g; return ESP_OK; }\n"
    "static inline esp_err_t gpio_hold_dis(gpio_num_t g) { (void)g; return ESP_OK; }\n",
)
write(MOCKS, "Client.h", '#pragma once\n#include "WiFiClient.h"\n')
write(MOCKS, "Adafruit_Si4713.h", '#pragma once\n#include "Arduino.h"\nclass Adafruit_Si4713 { public: explicit Adafruit_Si4713(int r=-1){(void)r;} bool begin(){return false;} };\n')
write(
    MOCKS,
    "USBHIDMouse.h",
    "#pragma once\n#include \"Arduino.h\"\n"
    "#define MOUSE_LEFT 0x01\n#define MOUSE_RIGHT 0x02\n#define MOUSE_MIDDLE 0x04\n#define MOUSE_BACKWARD 0x08\n#define MOUSE_FORWARD 0x10\n#define MOUSE_ALL 0x1F\n"
    "class USBHIDMouse {\n"
    "public:\n"
    "    void begin() {}\n"
    "    void end() {}\n"
    "    void click(uint8_t b = MOUSE_LEFT) { (void)b; }\n"
    "    void move(int8_t x, int8_t y, int8_t wheel = 0, int8_t pan = 0) { (void)x;(void)y;(void)wheel;(void)pan; }\n"
    "    void press(uint8_t b = MOUSE_LEFT) { (void)b; }\n"
    "    void release(uint8_t b = MOUSE_LEFT) { (void)b; }\n"
    "    bool isPressed(uint8_t b = MOUSE_LEFT) { (void)b; return false; }\n"
    "};\n",
)
write(
    MOCKS,
    "USBHIDKeyboard.h",
    "#pragma once\n#include \"Bad_Usb_Lib.h\"\n"
    "class USBHIDKeyboard : public HIDInterface {\n"
    "public:\n"
    "    void begin(const uint8_t *layout = KeyboardLayout_en_US) override { (void)layout; }\n"
    "    void end() override {}\n"
    "};\n",
)

# mbedtls forwarding headers
for m in ("ecp.h", "entropy.h", "ctr_drbg.h", "bignum.h"):
    write(HAL, f"mbedtls/{m}", '#pragma once\n#include "ecdsa.h"\n')

# Minimal cJSON implementation for rf_commands.cpp
write(
    HAL,
    "cJSON.h",
    "#pragma once\n#include <stdlib.h>\n#include <string.h>\n"
    "typedef struct cJSON {\n"
    "    struct cJSON *next, *prev, *child;\n"
    "    int type;\n"
    "    char *valuestring;\n"
    "    int valueint;\n"
    "    double valuedouble;\n"
    "    char *string;\n"
    "} cJSON;\n"
    "#define cJSON_Number (1 << 3)\n#define cJSON_String (1 << 4)\n#define cJSON_Array (1 << 5)\n#define cJSON_Object (1 << 6)\n"
    "static inline cJSON *cJSON_CreateObject(void) { return (cJSON*)calloc(1, sizeof(cJSON)); }\n"
    "static inline cJSON *cJSON_CreateArray(void) { return (cJSON*)calloc(1, sizeof(cJSON)); }\n"
    "static inline void cJSON_Delete(cJSON *c) { while (c) { cJSON *n = c->next; if (c->child) cJSON_Delete(c->child); free(c->valuestring); free(c->string); free(c); c = n; } }\n"
    "static inline void cJSON_AddItemToObject(cJSON *obj, const char *s, cJSON *item) { if (!obj || !item) return; item->string = strdup(s ? s : \"\"); item->next = obj->child; obj->child = item; }\n"
    "static inline void cJSON_AddItemToArray(cJSON *arr, cJSON *item) { if (!arr || !item) return; item->next = arr->child; arr->child = item; }\n"
    "static inline cJSON *cJSON_AddStringToObject(cJSON *obj, const char *n, const char *s) { cJSON *i = cJSON_CreateObject(); i->type = cJSON_String; i->valuestring = strdup(s ? s : \"\"); cJSON_AddItemToObject(obj, n, i); return i; }\n"
    "static inline cJSON *cJSON_AddNumberToObject(cJSON *obj, const char *n, double num) { cJSON *i = cJSON_CreateObject(); i->type = cJSON_Number; i->valuedouble = num; i->valueint = (int)num; cJSON_AddItemToObject(obj, n, i); return i; }\n"
    "static inline char *cJSON_PrintUnformatted(const cJSON *item) { (void)item; return strdup(\"{}\"); }\n"
    "static inline char *cJSON_Print(const cJSON *item) { return cJSON_PrintUnformatted(item); }\n",
)

# ESP-IDF forwarding headers
write(
    HAL,
    "soc/soc_caps.h",
    "#pragma once\n#define SOC_USB_OTG_SUPPORTED 0\n#define SOC_ADC_SUPPORTED 1\n#define SOC_RMT_SUPPORTED 1\n",
)
write(
    HAL,
    "soc/gpio_struct.h",
    "#pragma once\n#include <stdint.h>\n"
    "typedef struct { uint32_t out; uint32_t out_w1ts; uint32_t out_w1tc; uint32_t out1; uint32_t in; uint32_t in1; } gpio_dev_t;\n"
    "static gpio_dev_t GPIO;\n",
)
write(HAL, "driver/rtc_io.h", '#pragma once\n#include "gpio.h"\n')

for h in (
    "esp_err.h",
    "esp_system.h",
    "esp_log.h",
    "esp_timer.h",
    "esp_task_wdt.h",
    "esp_heap_caps.h",
    "esp32-hal-psram.h",
    "esp32-hal-periman.h",
    "esp_random.h",
    "esp_rom_crc.h",
    "esp_mac.h",
    "esp_chip_info.h",
    "esp_partition.h",
    "esp_ota_ops.h",
    "esp_event.h",
    "esp_netif.h",
    "esp_netif_net_stack.h",
    "esp_ping.h",
    "esp_vfs_fat.h",
    "esp_now.h",
    "esp_bt.h",
    "esp_eth.h",
    "nvs_flash.h",
):
    write(HAL, h, '#pragma once\n#include "esp_idf_shims.h"\n')

# Filesystem aliases
write(HAL, "SPIFFS.h", '#pragma once\n#include "LittleFS.h"\n#define SPIFFS LittleFS\n')
write(HAL, "FFat.h", '#pragma once\n#include "LittleFS.h"\n#define FFat LittleFS\n')
write(HAL, "PSRamFS.h", '#pragma once\n#include "LittleFS.h"\n#define PSRamFS LittleFS\n')
write(HAL, "SdFat.h", '#pragma once\n#include "SD.h"\n')

# Driver stubs (RMT, I2S, UART, SDMMC)
write(
    HAL,
    "driver/rmt_tx.h",
    "#pragma once\n#include <stdint.h>\n#include \"../esp_idf_shims.h\"\n"
    "typedef struct rmt_channel_t rmt_channel_t;\n"
    "typedef rmt_channel_t *rmt_channel_handle_t;\ntypedef void *rmt_encoder_handle_t;\n"
    "typedef struct { uint16_t duration0:15; uint16_t level0:1; uint16_t duration1:15; uint16_t level1:1; } rmt_symbol_word_t;\n"
    "typedef struct { int gpio_num; int clk_src; uint32_t resolution_hz; size_t mem_block_symbols; size_t trans_queue_depth; int intr_priority; struct { uint32_t invert_out:1; uint32_t with_dma:1; uint32_t io_loop_back:1; uint32_t allow_pd:1; } flags; } rmt_tx_channel_config_t;\n"
    "typedef struct { int loop_count; struct { uint32_t eot_level:1; } flags; } rmt_transmit_config_t;\n"
    "typedef struct { uint32_t frequency; float duty_cycle; struct { uint32_t polarity_active_low:1; } flags; } rmt_carrier_config_t;\n"
    "typedef struct { int dummy; } rmt_copy_encoder_config_t;\n"
    "#define RMT_CLK_SRC_DEFAULT 0\n"
    "static inline esp_err_t rmt_new_tx_channel(const rmt_tx_channel_config_t *c, rmt_channel_handle_t *h) { (void)c; if (h) *h = (rmt_channel_handle_t)1; return ESP_OK; }\n"
    "static inline esp_err_t rmt_apply_carrier(rmt_channel_handle_t h, const rmt_carrier_config_t *c) { (void)h; (void)c; return ESP_OK; }\n"
    "static inline esp_err_t rmt_new_copy_encoder(const rmt_copy_encoder_config_t *c, rmt_encoder_handle_t *e) { (void)c; if (e) *e = (void*)1; return ESP_OK; }\n"
    "static inline esp_err_t rmt_enable(rmt_channel_handle_t h) { (void)h; return ESP_OK; }\n"
    "static inline esp_err_t rmt_disable(rmt_channel_handle_t h) { (void)h; return ESP_OK; }\n"
    "static inline esp_err_t rmt_del_channel(rmt_channel_handle_t h) { (void)h; return ESP_OK; }\n"
    "static inline esp_err_t rmt_del_encoder(rmt_encoder_handle_t e) { (void)e; return ESP_OK; }\n"
    "static inline esp_err_t rmt_transmit(rmt_channel_handle_t h, rmt_encoder_handle_t e, const void *p, size_t sz, const rmt_transmit_config_t *c) { (void)h; (void)e; (void)p; (void)sz; (void)c; return ESP_OK; }\n"
    "static inline esp_err_t rmt_tx_wait_all_done(rmt_channel_handle_t h, int ms) { (void)h; (void)ms; return ESP_OK; }\n",
)
write(
    HAL,
    "driver/rmt_rx.h",
    "#pragma once\n#include \"rmt_tx.h\"\n"
    "typedef struct { rmt_symbol_word_t *received_symbols; size_t num_symbols; } rmt_rx_done_event_data_t;\n"
    "typedef bool (*rmt_rx_done_callback_t)(rmt_channel_handle_t, const rmt_rx_done_event_data_t *, void *);\n"
    "typedef struct { rmt_rx_done_callback_t on_recv_done; } rmt_rx_event_callbacks_t;\n"
    "typedef struct { int gpio_num; int clk_src; uint32_t resolution_hz; size_t mem_block_symbols; int intr_priority; struct { uint32_t invert_in:1; uint32_t with_dma:1; uint32_t io_loop_back:1; uint32_t allow_pd:1; } flags; } rmt_rx_channel_config_t;\n"
    "typedef struct { uint32_t signal_range_min_ns; uint32_t signal_range_max_ns; } rmt_receive_config_t;\n"
    "static inline esp_err_t rmt_new_rx_channel(const rmt_rx_channel_config_t *c, rmt_channel_handle_t *h) { (void)c; if (h) *h = (rmt_channel_handle_t)2; return ESP_OK; }\n"
    "static inline esp_err_t rmt_rx_register_event_callbacks(rmt_channel_handle_t h, const rmt_rx_event_callbacks_t *cb, void *u) { (void)h; (void)cb; (void)u; return ESP_OK; }\n"
    "static inline esp_err_t rmt_receive(rmt_channel_handle_t h, void *b, size_t sz, const rmt_receive_config_t *c) { (void)h; (void)b; (void)sz; (void)c; return ESP_OK; }\n",
)
write(
    HAL,
    "driver/i2s_common_shim.h",
    "#pragma once\n#include \"../esp_idf_shims.h\"\n"
    "typedef void *i2s_chan_handle_t;\n"
    "typedef enum { I2S_NUM_0 = 0, I2S_NUM_1 = 1, I2S_NUM_AUTO = 2 } i2s_port_t;\n"
    "typedef enum { I2S_ROLE_MASTER = 0, I2S_ROLE_SLAVE = 1 } i2s_role_t;\n"
    "typedef enum { I2S_CLK_SRC_DEFAULT = 0, I2S_CLK_SRC_PLL_160M = 1 } i2s_clock_src_t;\n"
    "typedef enum { I2S_MCLK_MULTIPLE_128 = 128, I2S_MCLK_MULTIPLE_256 = 256, I2S_MCLK_MULTIPLE_384 = 384 } i2s_mclk_multiple_t;\n"
    "typedef enum { I2S_DATA_BIT_WIDTH_8BIT = 8, I2S_DATA_BIT_WIDTH_16BIT = 16, I2S_DATA_BIT_WIDTH_24BIT = 24, I2S_DATA_BIT_WIDTH_32BIT = 32 } i2s_data_bit_width_t;\n"
    "typedef enum { I2S_SLOT_BIT_WIDTH_AUTO = 0, I2S_SLOT_BIT_WIDTH_16BIT = 16, I2S_SLOT_BIT_WIDTH_24BIT = 24, I2S_SLOT_BIT_WIDTH_32BIT = 32 } i2s_slot_bit_width_t;\n"
    "typedef enum { I2S_SLOT_MODE_MONO = 1, I2S_SLOT_MODE_STEREO = 2 } i2s_slot_mode_t;\n"
    "typedef enum { I2S_STD_SLOT_LEFT = 1, I2S_STD_SLOT_RIGHT = 2, I2S_STD_SLOT_BOTH = 3 } i2s_std_slot_mask_t;\n"
    "#define I2S_GPIO_UNUSED (-1)\n#define I2S_PIN_NO_CHANGE (-1)\n"
    "typedef struct { i2s_port_t id; i2s_role_t role; uint32_t dma_desc_num; uint32_t dma_frame_num; bool auto_clear; } i2s_chan_config_t;\n"
    "#define I2S_CHANNEL_DEFAULT_CONFIG(p, r) { (p), (r), 6, 240, true }\n"
    "typedef struct { uint32_t sample_rate_hz; i2s_clock_src_t clk_src; i2s_mclk_multiple_t mclk_multiple; uint32_t dn_sample_mode; } i2s_pdm_rx_clk_config_t;\n"
    "typedef struct { i2s_data_bit_width_t data_bit_width; i2s_slot_bit_width_t slot_bit_width; i2s_slot_mode_t slot_mode; int slot_mask; } i2s_pdm_rx_slot_config_t;\n"
    "typedef struct { int clk; int din; struct { uint32_t clk_inv:1; } invert_flags; } i2s_pdm_rx_gpio_config_t;\n"
    "typedef struct { i2s_pdm_rx_clk_config_t clk_cfg; i2s_pdm_rx_slot_config_t slot_cfg; i2s_pdm_rx_gpio_config_t gpio_cfg; } i2s_pdm_rx_config_t;\n"
    "typedef struct { uint32_t sample_rate_hz; i2s_clock_src_t clk_src; i2s_mclk_multiple_t mclk_multiple; } i2s_std_clk_config_t;\n"
    "typedef struct { i2s_data_bit_width_t data_bit_width; i2s_slot_bit_width_t slot_bit_width; i2s_slot_mode_t slot_mode; i2s_std_slot_mask_t slot_mask; uint32_t ws_width; bool ws_pol; bool bit_shift; bool left_align; bool big_endian; bool bit_order_lsb; } i2s_std_slot_config_t;\n"
    "typedef struct { int mclk; int bclk; int ws; int dout; int din; struct { uint32_t mclk_inv:1; uint32_t bclk_inv:1; uint32_t ws_inv:1; } invert_flags; } i2s_std_gpio_config_t;\n"
    "typedef struct { i2s_std_clk_config_t clk_cfg; i2s_std_slot_config_t slot_cfg; i2s_std_gpio_config_t gpio_cfg; } i2s_std_config_t;\n"
    "#define I2S_PDM_RX_CLK_DEFAULT_CONFIG(rate) { (uint32_t)(rate), I2S_CLK_SRC_DEFAULT, I2S_MCLK_MULTIPLE_256, 0 }\n"
    "#define I2S_PDM_RX_SLOT_DEFAULT_CONFIG(bits, mode) { (bits), (i2s_slot_bit_width_t)(bits), (mode), 1 }\n"
    "#define I2S_STD_CLK_DEFAULT_CONFIG(rate) { (uint32_t)(rate), I2S_CLK_SRC_DEFAULT, I2S_MCLK_MULTIPLE_256 }\n"
    "#define I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(bits, mode) { (bits), (i2s_slot_bit_width_t)(bits), (mode), I2S_STD_SLOT_BOTH, (uint32_t)(bits), false, true, false, false, false }\n"
    "#define I2S_STD_MSB_SLOT_DEFAULT_CONFIG(bits, mode) { (bits), (i2s_slot_bit_width_t)(bits), (mode), I2S_STD_SLOT_BOTH, (uint32_t)(bits), false, false, false, false, false }\n"
    "static inline esp_err_t i2s_new_channel(const i2s_chan_config_t *c, i2s_chan_handle_t *tx, i2s_chan_handle_t *rx) { (void)c; if (tx) *tx = (void*)1; if (rx) *rx = (void*)2; return ESP_OK; }\n"
    "static inline esp_err_t i2s_channel_init_pdm_rx_mode(i2s_chan_handle_t h, const i2s_pdm_rx_config_t *c) { (void)h;(void)c; return ESP_OK; }\n"
    "static inline esp_err_t i2s_channel_init_std_mode(i2s_chan_handle_t h, const i2s_std_config_t *c) { (void)h;(void)c; return ESP_OK; }\n"
    "static inline esp_err_t i2s_channel_enable(i2s_chan_handle_t h) { (void)h; return ESP_OK; }\n"
    "static inline esp_err_t i2s_channel_disable(i2s_chan_handle_t h) { (void)h; return ESP_OK; }\n"
    "static inline esp_err_t i2s_del_channel(i2s_chan_handle_t h) { (void)h; return ESP_OK; }\n"
    "static inline esp_err_t i2s_channel_read(i2s_chan_handle_t h, void *dst, size_t sz, size_t *rd, uint32_t to) { (void)h; if (dst && sz) memset(dst, 0, sz); if (rd) *rd = sz; (void)to; return ESP_OK; }\n"
    "static inline esp_err_t i2s_channel_write(i2s_chan_handle_t h, const void *src, size_t sz, size_t *wr, uint32_t to) { (void)h;(void)src; if (wr) *wr = sz; (void)to; return ESP_OK; }\n",
)
for dh in ("driver/i2s_std.h", "driver/i2s_pdm.h", "driver/i2s.h", "driver/uart.h", "driver/sdmmc_defs.h", "driver/sdmmc_host.h", "driver/sdmmc_types.h"):
    write(HAL, dh, '#pragma once\n#include "i2s_common_shim.h"\n')

# NimBLE forwarding headers
for nh in (
    "NimBLEServer.h",
    "NimBLEUtils.h",
    "NimBLEAdvertisedDevice.h",
    "NimBLEBeacon.h",
    "NimBLEScan.h",
    "NimBLEExtAdvertising.h",
    "NimBLECharacteristic.h",
    "NimBLEHIDDevice.h",
    "NimBLEAdvertising.h",
):
    write(MOCKS, nh, '#pragma once\n#include "NimBLEDevice.h"\n')

# FastLED mock (with literal constexpr CRGB, .red/.green/.blue aliases, named colors, fill_solid)
write(
    MOCKS,
    "FastLED.h",
    "#pragma once\n#include \"Arduino.h\"\n#include \"native_hal.h\"\n"
    "struct CRGB {\n"
    "    union {\n"
    "        struct {\n"
    "            union { uint8_t r; uint8_t red; };\n"
    "            union { uint8_t g; uint8_t green; };\n"
    "            union { uint8_t b; uint8_t blue; };\n"
    "        };\n"
    "        uint8_t raw[3];\n"
    "    };\n"
    "    constexpr CRGB() : r(0), g(0), b(0) {}\n"
    "    constexpr CRGB(uint8_t ir, uint8_t ig, uint8_t ib) : r(ir), g(ig), b(ib) {}\n"
    "    constexpr CRGB(uint32_t colorcode) : r((uint8_t)((colorcode >> 16) & 0xFF)), g((uint8_t)((colorcode >> 8) & 0xFF)), b((uint8_t)(colorcode & 0xFF)) {}\n"
    "    constexpr uint32_t as_uint32() const { return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b; }\n"
    "    constexpr bool operator==(const CRGB &rhs) const { return r == rhs.r && g == rhs.g && b == rhs.b; }\n"
    "    constexpr bool operator!=(const CRGB &rhs) const { return !(*this == rhs); }\n"
    "    friend constexpr bool operator==(uint32_t lhs, const CRGB &rhs) { return (lhs & 0xFFFFFFu) == rhs.as_uint32(); }\n"
    "    friend constexpr bool operator==(const CRGB &lhs, uint32_t rhs) { return lhs.as_uint32() == (rhs & 0xFFFFFFu); }\n"
    "    friend constexpr bool operator!=(uint32_t lhs, const CRGB &rhs) { return !(lhs == rhs); }\n"
    "    friend constexpr bool operator!=(const CRGB &lhs, uint32_t rhs) { return !(lhs == rhs); }\n"
    "    enum HTMLColorCode : uint32_t {\n"
    "        Black = 0x000000, Red = 0xFF0000, OrangeRed = 0xFF4500, Orange = 0xFFA500,\n"
    "        Yellow = 0xFFFF00, Green = 0x008000, LawnGreen = 0x7CFC00, Lime = 0x00FF00,\n"
    "        Cyan = 0x00FFFF, Blue = 0x0000FF, Purple = 0x800080, Magenta = 0xFF00FF,\n"
    "        DeepPink = 0xFF1493, Pink = 0xFFC0CB, White = 0xFFFFFF\n"
    "    };\n"
    "};\n"
    "static inline void fill_solid(struct CRGB *targetArray, int numToFill, const struct CRGB &color) {\n"
    "    for (int i = 0; i < numToFill; ++i) targetArray[i] = color;\n"
    "}\n"
    "enum EOrder { RGB = 0, GRB = 1, BGR = 2 };\n"
    "#define SK6812 1\n#define WS2812 2\n#define WS2812B 3\n#define NEOPIXEL 4\n"
    "class CLEDController {};\n"
    "class CFastLED {\n"
    "private: CRGB *_leds = nullptr; int _n = 0; uint8_t _bright = 255;\n"
    "public:\n"
    "    template<int CHIPSET, uint8_t PIN, EOrder ORDER = GRB> CLEDController &addLeds(CRGB *data, int nLedsOrOffset, int nLedsIfOffset = 0) {\n"
    "        static CLEDController ctrl; _leds = data; _n = nLedsIfOffset > 0 ? nLedsIfOffset : nLedsOrOffset; return ctrl;\n"
    "    }\n"
    "    template<template<uint8_t, EOrder> class CHIPSET, uint8_t PIN, EOrder ORDER = GRB> CLEDController &addLeds(CRGB *data, int n) {\n"
    "        static CLEDController ctrl; _leds = data; _n = n; return ctrl;\n"
    "    }\n"
    "    void setBrightness(uint8_t scale) { _bright = scale; }\n"
    "    uint8_t getBrightness() const { return _bright; }\n"
    "    void clear(bool writeData = false) { if (_leds && _n > 0) _leds[0] = CRGB(0,0,0); if (writeData) show(); }\n"
    "    void show() { if (_leds && _n > 0) { if (auto *s = native_hal_get_shm()) s->rgb_led_color = ((uint32_t)_leds[0].r << 16) | ((uint32_t)_leds[0].g << 8) | _leds[0].b; } }\n"
    "};\n"
    "extern CFastLED FastLED;\n",
)

# AsyncTCP / ESPAsyncWebServer / HTTPClient
write(MOCKS, "AsyncTCP.h", "#pragma once\n#include \"Arduino.h\"\nclass AsyncClient {};\nclass AsyncServer { public: explicit AsyncServer(uint16_t p){(void)p;} void begin(){} void end(){} };\n")
write(
    MOCKS,
    "ESPAsyncWebServer.h",
    "#pragma once\n#include \"Arduino.h\"\n#include \"FS.h\"\n#include <functional>\n"
    "typedef uint8_t WebRequestMethodComposite;\n"
    "#define HTTP_GET     0x01\n#define HTTP_POST    0x02\n#define HTTP_DELETE  0x04\n#define HTTP_PUT     0x08\n#define HTTP_PATCH   0x10\n#define HTTP_HEAD    0x20\n#define HTTP_OPTIONS 0x40\n#define HTTP_ANY     0x7f\n"
    "class AsyncWebParameter { String _n, _v; public: const String &name() const { return _n; } const String &value() const { return _v; } size_t size() const { return 0; } bool isFile() const { return false; } bool isPost() const { return false; } };\n"
    "class AsyncWebHeader { String _n, _v; public: const String &name() const { return _n; } const String &value() const { return _v; } };\n"
    "class AsyncWebServerResponse { public: virtual ~AsyncWebServerResponse() = default; bool addHeader(const String &n, const String &v){(void)n;(void)v;return true;} void setCode(int c){(void)c;} };\n"
    "class AsyncResponseStream : public AsyncWebServerResponse, public Print { public: size_t write(uint8_t) override { return 1; } };\n"
    "class AsyncWebServerRequest {\n"
    "public:\n"
    "    File _tempFile;\n"
    "    String url() const { return \"/\"; }\n"
    "    String host() const { return \"192.168.4.1\"; }\n"
    "    WebRequestMethodComposite method() const { return HTTP_GET; }\n"
    "    bool hasParam(const String &n, bool post = false, bool file = false) const { (void)n;(void)post;(void)file; return false; }\n"
    "    bool hasArg(const char *n) const { (void)n; return false; }\n"
    "    size_t args() const { return 0; }\n"
    "    String arg(const String &n) const { (void)n; return \"\"; }\n"
    "    String arg(size_t i) const { (void)i; return \"\"; }\n"
    "    String argName(size_t i) const { (void)i; return \"\"; }\n"
    "    bool hasHeader(const String &n) const { (void)n; return false; }\n"
    "    const AsyncWebHeader *getHeader(const String &n) const { (void)n; static AsyncWebHeader h; return &h; }\n"
    "    const AsyncWebParameter *getParam(const String &n, bool post = false, bool file = false) const { (void)n;(void)post;(void)file; return nullptr; }\n"
    "    const AsyncWebParameter *getParam(size_t i) const { (void)i; return nullptr; }\n"
    "    size_t params() const { return 0; }\n"
    "    bool authenticate(const char *u, const char *p) { (void)u;(void)p; return true; }\n"
    "    void requestAuthentication() {}\n"
    "    void redirect(const String &url) { (void)url; }\n"
    "    void send(int code, const String &contentType = String(), const String &content = String()) { (void)code;(void)contentType;(void)content; }\n"
    "    void send(int code, const String &contentType, const uint8_t *data, size_t len) { (void)code;(void)contentType;(void)data;(void)len; }\n"
    "    void send(FS &fs, const String &path, const String &contentType = String(), bool download = false) { (void)fs;(void)path;(void)contentType;(void)download; }\n"
    "    void send(AsyncWebServerResponse *response) { delete response; }\n"
    "    AsyncWebServerResponse *beginResponse(int code, const String &contentType = String(), const String &content = String()) { (void)code;(void)contentType;(void)content; return new AsyncWebServerResponse(); }\n"
    "    AsyncWebServerResponse *beginResponse(int code, const String &contentType, const uint8_t *data, size_t len) { (void)code;(void)contentType;(void)data;(void)len; return new AsyncWebServerResponse(); }\n"
    "    AsyncWebServerResponse *beginResponse(FS &fs, const String &path, const String &contentType = String(), bool download = false) { (void)fs;(void)path;(void)contentType;(void)download; return new AsyncWebServerResponse(); }\n"
    "    AsyncWebServerResponse *beginResponse_P(int code, const String &contentType, const uint8_t *data, size_t len) { (void)code;(void)contentType;(void)data;(void)len; return new AsyncWebServerResponse(); }\n"
    "    AsyncWebServerResponse *beginChunkedResponse(const String &contentType, std::function<size_t(uint8_t*, size_t, size_t)> cb) { (void)contentType;(void)cb; return new AsyncWebServerResponse(); }\n"
    "    AsyncResponseStream *beginResponseStream(const String &contentType) { (void)contentType; return new AsyncResponseStream(); }\n"
    "};\n"
    "typedef std::function<void(AsyncWebServerRequest *request)> ArRequestHandlerFunction;\n"
    "typedef std::function<void(AsyncWebServerRequest *request, const String &filename, size_t index, uint8_t *data, size_t len, bool final)> ArUploadHandlerFunction;\n"
    "typedef std::function<void(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total)> ArBodyHandlerFunction;\n"
    "class AsyncWebHandler {\n"
    "public:\n"
    "    virtual ~AsyncWebHandler() = default;\n"
    "    virtual bool canHandle(AsyncWebServerRequest *request) const { (void)request; return false; }\n"
    "    virtual bool canHandle(AsyncWebServerRequest *request) { (void)request; return false; }\n"
    "    virtual void handleRequest(AsyncWebServerRequest *request) { (void)request; }\n"
    "    virtual bool isRequestHandlerTrivial() const { return true; }\n"
    "    AsyncWebHandler &setFilter(std::function<bool(AsyncWebServerRequest *)> fn) { (void)fn; return *this; }\n"
    "};\n"
    "static inline bool ON_AP_FILTER(AsyncWebServerRequest *r) { (void)r; return true; }\n"
    "static inline bool ON_STA_FILTER(AsyncWebServerRequest *r) { (void)r; return true; }\n"
    "class AsyncCallbackWebHandler : public AsyncWebHandler {};\n"
    "class AsyncStaticWebHandler : public AsyncWebHandler { public: AsyncStaticWebHandler &setDefaultFile(const char *f){(void)f; return *this;} AsyncStaticWebHandler &setAuthentication(const char *u, const char *p){(void)u;(void)p; return *this;} };\n"
    "class DefaultHeaders { public: static DefaultHeaders &Instance() { static DefaultHeaders d; return d; } void addHeader(const String &n, const String &v){(void)n;(void)v;} };\n"
    "class AsyncWebSocketClient { public: uint32_t id() const { return 1; } void text(const String &m){(void)m;} void binary(uint8_t *d, size_t l){(void)d;(void)l;} };\n"
    "enum AwsEventType { WS_EVT_CONNECT, WS_EVT_DISCONNECT, WS_EVT_PONG, WS_EVT_ERROR, WS_EVT_DATA };\n"
    "struct AwsFrameInfo { bool final; uint8_t opcode; uint64_t len; uint64_t index; };\n"
    "#define WS_TEXT 1\n#define WS_BINARY 2\n"
    "class AsyncWebSocket : public AsyncWebHandler {\n"
    "public:\n"
    "    explicit AsyncWebSocket(const String &url) { (void)url; }\n"
    "    template<typename T> void onEvent(T cb) { (void)cb; }\n"
    "    void cleanupClients() {}\n"
    "    size_t count() const { return 0; }\n"
    "    void textAll(const String &m) { (void)m; }\n"
    "    void textAll(const char *m) { (void)m; }\n"
    "    void binaryAll(uint8_t *d, size_t len) { (void)d;(void)len; }\n"
    "    void closeAll() {}\n"
    "};\n"
    "class AsyncWebServer {\n"
    "private: AsyncCallbackWebHandler _h; AsyncStaticWebHandler _sh;\n"
    "public:\n"
    "    explicit AsyncWebServer(uint16_t port) { (void)port; }\n"
    "    void begin() {}\n"
    "    void end() {}\n"
    "    void reset() {}\n"
    "    AsyncWebHandler &addHandler(AsyncWebHandler *h) { return h ? *h : _h; }\n"
    "    AsyncCallbackWebHandler &on(const char *uri, ArRequestHandlerFunction onRequest) { (void)uri;(void)onRequest; return _h; }\n"
    "    AsyncCallbackWebHandler &on(const char *uri, WebRequestMethodComposite method, ArRequestHandlerFunction onRequest, ArUploadHandlerFunction onUpload = nullptr, ArBodyHandlerFunction onBody = nullptr) { (void)uri;(void)method;(void)onRequest;(void)onUpload;(void)onBody; return _h; }\n"
    "    AsyncStaticWebHandler &serveStatic(const char *uri, FS &fs, const char *path, const char *cache_control = nullptr) { (void)uri;(void)fs;(void)path;(void)cache_control; return _sh; }\n"
    "    void onNotFound(ArRequestHandlerFunction fn) { (void)fn; }\n"
    "};\n",
)
write(
    MOCKS,
    "HTTPClient.h",
    "#pragma once\n#include \"Arduino.h\"\n#include \"WiFiClient.h\"\n#include \"WiFiClientSecure.h\"\n"
    "#define HTTP_CODE_OK 200\n#define HTTPC_STRICT_FOLLOW_REDIRECTS 1\n"
    "class HTTPClient {\n"
    "public:\n"
    "    bool begin(const String &url) { (void)url; return true; }\n"
    "    bool begin(WiFiClient &c, const String &url) { (void)c;(void)url; return true; }\n"
    "    void end() {}\n"
    "    bool connected() { return false; }\n"
    "    void setReuse(bool canReuse) { (void)canReuse; }\n"
    "    void addHeader(const String &n, const String &v, bool first = false, bool replace = true) { (void)n;(void)v;(void)first;(void)replace; }\n"
    "    void collectAllHeaders(bool collectAll = true) { (void)collectAll; }\n"
    "    void collectHeaders(const char *headerKeys[], const size_t headerKeysCount) { (void)headerKeys;(void)headerKeysCount; }\n"
    "    int headers() { return 0; }\n"
    "    String header(const char *name) { (void)name; return \"\"; }\n"
    "    String header(size_t i) { (void)i; return \"\"; }\n"
    "    String headerName(size_t i) { (void)i; return \"\"; }\n"
    "    bool hasHeader(const char *name) { (void)name; return false; }\n"
    "    void setConnectTimeout(int32_t ms) { (void)ms; }\n"
    "    void setTimeout(uint16_t ms) { (void)ms; }\n"
    "    void setFollowRedirects(int f) { (void)f; }\n"
    "    int GET() { return -1; }\n"
    "    int POST(const String &p) { (void)p; return -1; }\n"
    "    int POST(uint8_t *p, size_t sz) { (void)p;(void)sz; return -1; }\n"
    "    int sendRequest(const char *type, const String &payload = \"\") { (void)type;(void)payload; return -1; }\n"
    "    int sendRequest(const char *type, uint8_t *payload, size_t size) { (void)type;(void)payload;(void)size; return -1; }\n"
    "    int getSize() const { return 0; }\n"
    "    String getString() { return \"\"; }\n"
    "    WiFiClient *getStreamPtr() { static WiFiClient c; return &c; }\n"
    "    String errorToString(int e) { return String(e); }\n"
    "};\n",
)

# IRsend + IRutils + TinyUSB + USB + Audio updates
write(
    MOCKS,
    "IRsend.h",
    "#pragma once\n#include \"IRremoteESP8266.h\"\n"
    "class IRsend {\n"
    "public:\n"
    "    explicit IRsend(uint16_t pin, bool inverted = false, bool use_modulation = true) { (void)pin;(void)inverted;(void)use_modulation; }\n"
    "    void begin() {}\n"
    "    bool send(decode_type_t type, uint64_t data, uint16_t nbits = 32, uint16_t repeat = 0) { (void)type;(void)nbits;(void)repeat; rec((uint32_t)data); return true; }\n"
    "    bool send(decode_type_t type, const unsigned char state[], uint16_t nbytes) { (void)type; rec(nbytes > 0 && state ? state[0] : 0); return true; }\n"
    "    void sendRaw(const uint16_t buf[], uint16_t len, uint16_t hz) { (void)buf;(void)len; rec(hz); }\n"
    "    void sendNEC(uint64_t data, uint16_t nbits = 32, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }\n"
    "    void sendSony(uint64_t data, uint16_t nbits = 12, uint16_t repeat = 2) { (void)nbits;(void)repeat; rec((uint32_t)data); }\n"
    "    void sendRC5(uint64_t data, uint16_t nbits = 12, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }\n"
    "    void sendRC6(uint64_t data, uint16_t nbits = 20, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }\n"
    "    void sendSamsung(uint64_t data, uint16_t nbits = 32, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }\n"
    "    void sendSAMSUNG(uint64_t data, uint16_t nbits = 32, uint16_t repeat = 0) { sendSamsung(data, nbits, repeat); }\n"
    "    void sendLG(uint64_t data, uint16_t nbits = 28, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }\n"
    "    void sendPanasonic(uint16_t address, uint32_t data, uint16_t nbits = 48, uint16_t repeat = 0) { (void)address;(void)nbits;(void)repeat; rec(data); }\n"
    "    void sendPanasonic64(uint64_t data, uint16_t nbits = 48, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }\n"
    "    void sendKaseikyo(uint64_t data, uint16_t nbits = 48, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }\n"
    "    void sendJVC(uint64_t data, uint16_t nbits = 16, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }\n"
    "    void sendSharpRaw(uint64_t data, uint16_t nbits = 15, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }\n"
    "    void sendDenon(uint64_t data, uint16_t nbits = 15, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }\n"
    "    void sendPioneer(uint64_t data, uint16_t nbits = 64, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }\n"
    "    void sendRCA(uint64_t data, uint16_t nbits = 24, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }\n"
    "    void sendCoolix(uint64_t data, uint16_t nbits = 24, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }\n"
    "    void sendWhynter(uint64_t data, uint16_t nbits = 32, uint16_t repeat = 0) { (void)nbits;(void)repeat; rec((uint32_t)data); }\n"
    "    void sendSherwood(uint64_t data, uint16_t nbits = 32, uint16_t repeat = 2) { (void)nbits;(void)repeat; rec((uint32_t)data); }\n"
    "    uint64_t encodeRC5(uint8_t a, uint8_t c, bool t = false) { return ((uint64_t)a << 6) | c | (t ? 0x800 : 0); }\n"
    "    uint64_t encodeRC5X(uint8_t a, uint8_t c, bool t = false) { return ((uint64_t)a << 6) | c | (t ? 0x800 : 0); }\n"
    "    uint64_t encodeRC6(uint32_t a, uint8_t c, uint16_t mode = 0) { (void)mode; return ((uint64_t)a << 8) | c; }\n"
    "    uint32_t encodeNEC(uint16_t a, uint16_t c) { return ((uint32_t)a << 16) | c; }\n"
    "    uint32_t encodeSony(uint16_t nbits, uint16_t cmd, uint16_t addr, uint16_t ext = 0) { (void)nbits;(void)ext; return ((uint32_t)addr << 7) | cmd; }\n"
    "    uint32_t encodeSAMSUNG(uint8_t a, uint8_t c) { return ((uint32_t)a << 16) | c; }\n"
    "    uint32_t encodeLG(uint16_t a, uint16_t c) { return ((uint32_t)a << 16) | c; }\n"
    "    uint64_t encodePanasonic(uint16_t m, uint8_t d, uint8_t sd, uint8_t f) { return ((uint64_t)m << 32) | ((uint64_t)d << 16) | ((uint64_t)sd << 8) | f; }\n"
    "    uint16_t encodeJVC(uint8_t a, uint8_t c) { return ((uint16_t)a << 8) | c; }\n"
    "    uint16_t encodeSharp(uint16_t a, uint16_t c, uint16_t exp = 1, uint16_t chk = 2, bool MSB = false) { (void)exp;(void)chk;(void)MSB; return (uint16_t)((a << 8) | c); }\n"
    "private:\n"
    "    static void rec(uint32_t code) { if (auto *s = native_hal_get_shm()) { s->ir_tx_count++; s->last_ir_code = code; } }\n"
    "};\n",
)
write(
    MOCKS,
    "IRutils.h",
    "#pragma once\n#include \"IRrecv.h\"\n"
    "static inline bool hasACState(const decode_type_t protocol) { (void)protocol; return false; }\n"
    "static inline String typeToString(const decode_type_t protocol, const bool isRepeat = false) { (void)protocol;(void)isRepeat; return \"NEC\"; }\n"
    "static inline decode_type_t strToDecodeType(const char *str) { (void)str; return NEC; }\n"
    "static inline String resultToHumanReadableBasic(const decode_results * const results) { (void)results; return \"\"; }\n"
    "static inline String resultToSourceCode(const decode_results * const results) { (void)results; return \"\"; }\n"
    "static inline uint16_t getCorrectedRawLength(const decode_results * const results) { return results ? results->rawlen : 0; }\n"
    "static inline uint16_t *resultToRawArray(const decode_results * const decode) { (void)decode; return new uint16_t[1]{0}; }\n"
    "static inline String uint64ToString(uint64_t input, uint8_t base = 16) { return String((unsigned long long)input, base); }\n",
)
write(
    MOCKS,
    "USB.h",
    "#pragma once\n#include \"Arduino.h\"\n"
    "class ESPUSB {\n"
    "public:\n"
    "    bool begin() { return true; }\n"
    "    bool enableDFU() { return true; }\n"
    "    void VID(uint16_t v) { (void)v; }\n"
    "    void PID(uint16_t p) { (void)p; }\n"
    "    void productName(const char *s) { (void)s; }\n"
    "    void manufacturerName(const char *s) { (void)s; }\n"
    "    void serialNumber(const char *s) { (void)s; }\n"
    "    void usbClass(uint8_t c) { (void)c; }\n"
    "    void usbSubClass(uint8_t c) { (void)c; }\n"
    "    void usbProtocol(uint8_t p) { (void)p; }\n"
    "    void usbAttributes(uint8_t a) { (void)a; }\n"
    "    void usbPower(uint16_t m) { (void)m; }\n"
    "    void webUSB(bool e) { (void)e; }\n"
    "    template<typename T> void onEvent(T cb) { (void)cb; }\n"
    "    template<typename T> void onEvent(int ev, T cb) { (void)ev;(void)cb; }\n"
    "};\n"
    "extern ESPUSB USB;\n",
)
write(
    MOCKS,
    "tusb.h",
    "#pragma once\n#include <stdbool.h>\n#include <stdint.h>\n"
    "#define TUSB_DESC_HID_REPORT 0x22\n"
    "#define HID_USAGE_PAGE_DESKTOP 0x01\n#define HID_USAGE_DESKTOP_KEYBOARD 0x06\n#define HID_USAGE_DESKTOP_MOUSE 0x02\n"
    "#define TUD_HID_REPORT_DESC_KEYBOARD(...) 0x00\n#define TUD_HID_REPORT_DESC_MOUSE(...) 0x00\n#define TUD_HID_REPORT_DESC_CONSUMER(...) 0x00\n"
    "#define CFG_TUD_HID 1\n#define CFG_TUD_HID_EP_BUFSIZE 64\n"
    "static inline bool tud_mounted(void) { return false; }\n"
    "static inline bool tud_ready(void) { return false; }\n"
    "static inline bool tud_suspended(void) { return false; }\n"
    "static inline bool tud_remote_wakeup(void) { return false; }\n"
    "static inline bool tud_hid_n_ready(uint8_t itf) { (void)itf; return true; }\n"
    "static inline bool tud_hid_ready(void) { return true; }\n"
    "static inline bool tud_hid_n_report(uint8_t itf, uint8_t report_id, const void *report, uint16_t len) { (void)itf;(void)report_id;(void)report;(void)len; return true; }\n"
    "static inline bool tud_hid_report(uint8_t report_id, const void *report, uint16_t len) { (void)report_id;(void)report;(void)len; return true; }\n",
)
write(
    MOCKS,
    "esp32-hal-tinyusb.h",
    "#pragma once\n#include \"tusb.h\"\n"
    "static inline uint16_t tinyusb_add_string_descriptor(const char *str) { (void)str; return 1; }\n",
)

# Add AudioGeneratorOpus to ESP8266Audio.h + AudioGeneratorOpus.h
esp_audio = (MOCKS / "ESP8266Audio.h").read_text(encoding="utf-8")
if "AudioGeneratorOpus" not in esp_audio:
    esp_audio += "class AudioGeneratorOpus : public AudioGenerator {};\n"
    write(MOCKS, "ESP8266Audio.h", esp_audio)
write(MOCKS, "AudioGeneratorOpus.h", '#pragma once\n#include "ESP8266Audio.h"\n')

# Host-portable OneWire mock (replaces ESP32 direct-register OneWire_direct_gpio.h)
write(
    MOCKS,
    "OneWire.h",
    "#pragma once\n#include \"Arduino.h\"\n"
    "class OneWire {\n"
    "public:\n"
    "    OneWire() = default;\n"
    "    explicit OneWire(uint8_t pin) { begin(pin); }\n"
    "    void begin(uint8_t pin) { (void)pin; }\n"
    "    uint8_t reset(void) { return 0; }\n"
    "    void select(const uint8_t rom[8]) { (void)rom; }\n"
    "    void skip(void) {}\n"
    "    void write(uint8_t v, uint8_t power = 0) { (void)v;(void)power; }\n"
    "    void write_bytes(const uint8_t *buf, uint16_t count, bool power = false) { (void)buf;(void)count;(void)power; }\n"
    "    uint8_t read(void) { return 0; }\n"
    "    void read_bytes(uint8_t *buf, uint16_t count) { if (buf && count) memset(buf, 0, count); }\n"
    "    void write_bit(uint8_t v) { (void)v; }\n"
    "    uint8_t read_bit(void) { return 0; }\n"
    "    void depower(void) {}\n"
    "    void reset_search() {}\n"
    "    void target_search(uint8_t family_code) { (void)family_code; }\n"
    "    bool search(uint8_t *newAddr, bool search_mode = true) { (void)newAddr;(void)search_mode; return false; }\n"
    "    static uint8_t crc8(const uint8_t *addr, uint8_t len) {\n"
    "        uint8_t crc = 0;\n"
    "        while (len--) {\n"
    "            uint8_t inbyte = *addr++;\n"
    "            for (uint8_t i = 8; i; i--) {\n"
    "                uint8_t mix = (crc ^ inbyte) & 0x01;\n"
    "                crc >>= 1;\n"
    "                if (mix) crc ^= 0x8C;\n"
    "                inbyte >>= 1;\n"
    "            }\n"
    "        }\n"
    "        return crc;\n"
    "    }\n"
    "};\n",
)

# Unified lwIP headers (single lwip_common.h included by all lwip/*.h to avoid redefinitions)
write(
    MOCKS,
    "lwip/lwip_common.h",
    "#pragma once\n#include <stdint.h>\n#include <stddef.h>\n#include <stdlib.h>\n#include <string.h>\n#include <arpa/inet.h>\n"
    "typedef int8_t err_t;\n"
    "#define ERR_OK 0\n"
    "struct eth_addr { uint8_t addr[6]; };\n"
    "struct eth_hdr { struct eth_addr dest; struct eth_addr src; uint16_t type; };\n"
    "typedef struct { uint32_t addr; } ip4_addr_t;\n"
    "typedef struct { union { ip4_addr_t ip4; } u_addr; uint8_t type; uint32_t addr; } ip_addr_t;\n"
    "struct pbuf { struct pbuf *next; void *payload; uint16_t tot_len; uint16_t len; uint8_t type_internal; uint8_t flags; uint8_t ref; uint8_t if_idx; };\n"
    "typedef enum { PBUF_TRANSPORT = 0, PBUF_IP, PBUF_LINK, PBUF_RAW_TX, PBUF_RAW } pbuf_layer;\n"
    "typedef enum { PBUF_RAM = 0, PBUF_ROM, PBUF_REF, PBUF_POOL } pbuf_type;\n"
    "static inline struct pbuf *pbuf_alloc(pbuf_layer l, uint16_t length, pbuf_type t) {\n"
    "    (void)l;(void)t;\n"
    "    struct pbuf *p = (struct pbuf *)calloc(1, sizeof(struct pbuf) + length);\n"
    "    if (p) { p->payload = (uint8_t *)(p + 1); p->tot_len = length; p->len = length; p->ref = 1; }\n"
    "    return p;\n"
    "}\n"
    "static inline uint8_t pbuf_free(struct pbuf *p) { if (p) free(p); return 1; }\n"
    "struct netif;\n"
    "typedef err_t (*netif_linkoutput_fn)(struct netif *netif, struct pbuf *p);\n"
    "struct netif {\n"
    "    struct netif *next = nullptr;\n"
    "    ip_addr_t ip_addr{};\n"
    "    ip_addr_t netmask{};\n"
    "    ip_addr_t gw{};\n"
    "    netif_linkoutput_fn linkoutput = nullptr;\n"
    "    uint8_t hwaddr[6]{};\n"
    "    uint8_t hwaddr_len = 6;\n"
    "    char name[2]{'e','n'};\n"
    "    uint8_t num = 0;\n"
    "    uint8_t flags = 0;\n"
    "};\n"
    "static inline netif *netif_list = nullptr;\n"
    "static inline netif *netif_default = nullptr;\n"
    "static inline void dns_setserver(uint8_t idx, const ip_addr_t *dns) { (void)idx;(void)dns; }\n"
    "static inline const ip_addr_t *dns_getserver(uint8_t idx) { (void)idx; static ip_addr_t z{}; return &z; }\n"
    "static inline ssize_t etharp_find_addr(struct netif *n, const ip4_addr_t *ipaddr, struct eth_addr **eth_ret, const ip4_addr_t **ip_ret) {\n"
    "    (void)n;(void)ipaddr;(void)eth_ret;(void)ip_ret; return -1;\n"
    "}\n"
    "static inline err_t etharp_request(struct netif *n, const ip4_addr_t *ipaddr) { (void)n;(void)ipaddr; return ERR_OK; }\n"
    "static inline int etharp_get_entry(size_t i, ip4_addr_t **ipaddr, struct netif **n, struct eth_addr **eth_ret) {\n"
    "    (void)i;(void)ipaddr;(void)n;(void)eth_ret; return 0;\n"
    "}\n"
    "struct ip_hdr {\n"
    "    uint8_t _v_hl; uint8_t _tos; uint16_t _len; uint16_t _id; uint16_t _offset; uint8_t _ttl; uint8_t _proto; uint16_t _chksum;\n"
    "    ip4_addr_t src; ip4_addr_t dest;\n"
    "};\n"
    "struct udp_hdr { uint16_t src; uint16_t dest; uint16_t len; uint16_t chksum; };\n"
    "struct dhcp_msg {\n"
    "    uint8_t op; uint8_t htype; uint8_t hlen; uint8_t hops;\n"
    "    uint32_t xid; uint16_t secs; uint16_t flags;\n"
    "    ip4_addr_t ciaddr; ip4_addr_t yiaddr; ip4_addr_t siaddr; ip4_addr_t giaddr;\n"
    "    uint8_t chaddr[16]; uint8_t sname[64]; uint8_t file[128];\n"
    "    uint32_t cookie; uint8_t options[68];\n"
    "};\n",
)
for lh in (
    "lwip/dns.h",
    "lwip/err.h",
    "lwip/etharp.h",
    "lwip/igmp.h",
    "lwip/inet.h",
    "lwip/init.h",
    "lwip/ip_addr.h",
    "lwip/mem.h",
    "lwip/memp.h",
    "lwip/netif.h",
    "lwip/pbuf.h",
    "lwip/sys.h",
    "lwip/timeouts.h",
    "lwip/udp.h",
    "lwip/prot/dhcp.h",
    "lwip/prot/ethernet.h",
    "lwip/prot/ip4.h",
    "lwipopts.h",
):
    write(MOCKS, lh, '#pragma once\n#include "lwip/lwip_common.h"\n')

print("Updated native forwarding & mock headers.")
