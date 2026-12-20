#pragma once
#include "../esp_idf_shims.h"
typedef void *i2s_chan_handle_t;
typedef enum { I2S_NUM_0 = 0, I2S_NUM_1 = 1, I2S_NUM_AUTO = 2 } i2s_port_t;
typedef enum { I2S_ROLE_MASTER = 0, I2S_ROLE_SLAVE = 1 } i2s_role_t;
typedef enum { I2S_CLK_SRC_DEFAULT = 0, I2S_CLK_SRC_PLL_160M = 1 } i2s_clock_src_t;
typedef enum { I2S_MCLK_MULTIPLE_128 = 128, I2S_MCLK_MULTIPLE_256 = 256, I2S_MCLK_MULTIPLE_384 = 384 } i2s_mclk_multiple_t;
typedef enum { I2S_DATA_BIT_WIDTH_8BIT = 8, I2S_DATA_BIT_WIDTH_16BIT = 16, I2S_DATA_BIT_WIDTH_24BIT = 24, I2S_DATA_BIT_WIDTH_32BIT = 32 } i2s_data_bit_width_t;
typedef enum { I2S_SLOT_BIT_WIDTH_AUTO = 0, I2S_SLOT_BIT_WIDTH_16BIT = 16, I2S_SLOT_BIT_WIDTH_24BIT = 24, I2S_SLOT_BIT_WIDTH_32BIT = 32 } i2s_slot_bit_width_t;
typedef enum { I2S_SLOT_MODE_MONO = 1, I2S_SLOT_MODE_STEREO = 2 } i2s_slot_mode_t;
typedef enum { I2S_STD_SLOT_LEFT = 1, I2S_STD_SLOT_RIGHT = 2, I2S_STD_SLOT_BOTH = 3 } i2s_std_slot_mask_t;
#define I2S_GPIO_UNUSED (-1)
#define I2S_PIN_NO_CHANGE (-1)
typedef struct { i2s_port_t id; i2s_role_t role; uint32_t dma_desc_num; uint32_t dma_frame_num; bool auto_clear; } i2s_chan_config_t;
#define I2S_CHANNEL_DEFAULT_CONFIG(p, r) { (p), (r), 6, 240, true }
typedef struct { uint32_t sample_rate_hz; i2s_clock_src_t clk_src; i2s_mclk_multiple_t mclk_multiple; uint32_t dn_sample_mode; } i2s_pdm_rx_clk_config_t;
typedef struct { i2s_data_bit_width_t data_bit_width; i2s_slot_bit_width_t slot_bit_width; i2s_slot_mode_t slot_mode; int slot_mask; } i2s_pdm_rx_slot_config_t;
typedef struct { int clk; int din; struct { uint32_t clk_inv:1; } invert_flags; } i2s_pdm_rx_gpio_config_t;
typedef struct { i2s_pdm_rx_clk_config_t clk_cfg; i2s_pdm_rx_slot_config_t slot_cfg; i2s_pdm_rx_gpio_config_t gpio_cfg; } i2s_pdm_rx_config_t;
typedef struct { uint32_t sample_rate_hz; i2s_clock_src_t clk_src; i2s_mclk_multiple_t mclk_multiple; } i2s_std_clk_config_t;
typedef struct { i2s_data_bit_width_t data_bit_width; i2s_slot_bit_width_t slot_bit_width; i2s_slot_mode_t slot_mode; i2s_std_slot_mask_t slot_mask; uint32_t ws_width; bool ws_pol; bool bit_shift; bool left_align; bool big_endian; bool bit_order_lsb; } i2s_std_slot_config_t;
typedef struct { int mclk; int bclk; int ws; int dout; int din; struct { uint32_t mclk_inv:1; uint32_t bclk_inv:1; uint32_t ws_inv:1; } invert_flags; } i2s_std_gpio_config_t;
typedef struct { i2s_std_clk_config_t clk_cfg; i2s_std_slot_config_t slot_cfg; i2s_std_gpio_config_t gpio_cfg; } i2s_std_config_t;
#define I2S_PDM_RX_CLK_DEFAULT_CONFIG(rate) { (uint32_t)(rate), I2S_CLK_SRC_DEFAULT, I2S_MCLK_MULTIPLE_256, 0 }
#define I2S_PDM_RX_SLOT_DEFAULT_CONFIG(bits, mode) { (bits), (i2s_slot_bit_width_t)(bits), (mode), 1 }
#define I2S_STD_CLK_DEFAULT_CONFIG(rate) { (uint32_t)(rate), I2S_CLK_SRC_DEFAULT, I2S_MCLK_MULTIPLE_256 }
#define I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(bits, mode) { (bits), (i2s_slot_bit_width_t)(bits), (mode), I2S_STD_SLOT_BOTH, (uint32_t)(bits), false, true, false, false, false }
#define I2S_STD_MSB_SLOT_DEFAULT_CONFIG(bits, mode) { (bits), (i2s_slot_bit_width_t)(bits), (mode), I2S_STD_SLOT_BOTH, (uint32_t)(bits), false, false, false, false, false }
static inline esp_err_t i2s_new_channel(const i2s_chan_config_t *c, i2s_chan_handle_t *tx, i2s_chan_handle_t *rx) { (void)c; if (tx) *tx = (void*)1; if (rx) *rx = (void*)2; return ESP_OK; }
static inline esp_err_t i2s_channel_init_pdm_rx_mode(i2s_chan_handle_t h, const i2s_pdm_rx_config_t *c) { (void)h;(void)c; return ESP_OK; }
static inline esp_err_t i2s_channel_init_std_mode(i2s_chan_handle_t h, const i2s_std_config_t *c) { (void)h;(void)c; return ESP_OK; }
static inline esp_err_t i2s_channel_enable(i2s_chan_handle_t h) { (void)h; return ESP_OK; }
static inline esp_err_t i2s_channel_disable(i2s_chan_handle_t h) { (void)h; return ESP_OK; }
static inline esp_err_t i2s_del_channel(i2s_chan_handle_t h) { (void)h; return ESP_OK; }
static inline esp_err_t i2s_channel_read(i2s_chan_handle_t h, void *dst, size_t sz, size_t *rd, uint32_t to) { (void)h; if (dst && sz) memset(dst, 0, sz); if (rd) *rd = sz; (void)to; return ESP_OK; }
static inline esp_err_t i2s_channel_write(i2s_chan_handle_t h, const void *src, size_t sz, size_t *wr, uint32_t to) { (void)h;(void)src; if (wr) *wr = sz; (void)to; return ESP_OK; }
