#pragma once
#include <stdint.h>
#include "../esp_idf_shims.h"
typedef struct rmt_channel_t rmt_channel_t;
typedef rmt_channel_t *rmt_channel_handle_t;
typedef void *rmt_encoder_handle_t;
typedef struct { uint16_t duration0:15; uint16_t level0:1; uint16_t duration1:15; uint16_t level1:1; } rmt_symbol_word_t;
typedef struct { int gpio_num; int clk_src; uint32_t resolution_hz; size_t mem_block_symbols; size_t trans_queue_depth; int intr_priority; struct { uint32_t invert_out:1; uint32_t with_dma:1; uint32_t io_loop_back:1; uint32_t allow_pd:1; } flags; } rmt_tx_channel_config_t;
typedef struct { int loop_count; struct { uint32_t eot_level:1; } flags; } rmt_transmit_config_t;
typedef struct { uint32_t frequency; float duty_cycle; struct { uint32_t polarity_active_low:1; } flags; } rmt_carrier_config_t;
typedef struct { int dummy; } rmt_copy_encoder_config_t;
#define RMT_CLK_SRC_DEFAULT 0
static inline esp_err_t rmt_new_tx_channel(const rmt_tx_channel_config_t *c, rmt_channel_handle_t *h) { (void)c; if (h) *h = (rmt_channel_handle_t)1; return ESP_OK; }
static inline esp_err_t rmt_apply_carrier(rmt_channel_handle_t h, const rmt_carrier_config_t *c) { (void)h; (void)c; return ESP_OK; }
static inline esp_err_t rmt_new_copy_encoder(const rmt_copy_encoder_config_t *c, rmt_encoder_handle_t *e) { (void)c; if (e) *e = (void*)1; return ESP_OK; }
static inline esp_err_t rmt_enable(rmt_channel_handle_t h) { (void)h; return ESP_OK; }
static inline esp_err_t rmt_disable(rmt_channel_handle_t h) { (void)h; return ESP_OK; }
static inline esp_err_t rmt_del_channel(rmt_channel_handle_t h) { (void)h; return ESP_OK; }
static inline esp_err_t rmt_del_encoder(rmt_encoder_handle_t e) { (void)e; return ESP_OK; }
static inline esp_err_t rmt_transmit(rmt_channel_handle_t h, rmt_encoder_handle_t e, const void *p, size_t sz, const rmt_transmit_config_t *c) { (void)h; (void)e; (void)p; (void)sz; (void)c; return ESP_OK; }
static inline esp_err_t rmt_tx_wait_all_done(rmt_channel_handle_t h, int ms) { (void)h; (void)ms; return ESP_OK; }
