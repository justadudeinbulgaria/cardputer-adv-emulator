#pragma once
#include "rmt_tx.h"
typedef struct { rmt_symbol_word_t *received_symbols; size_t num_symbols; } rmt_rx_done_event_data_t;
typedef bool (*rmt_rx_done_callback_t)(rmt_channel_handle_t, const rmt_rx_done_event_data_t *, void *);
typedef struct { rmt_rx_done_callback_t on_recv_done; } rmt_rx_event_callbacks_t;
typedef struct { int gpio_num; int clk_src; uint32_t resolution_hz; size_t mem_block_symbols; int intr_priority; struct { uint32_t invert_in:1; uint32_t with_dma:1; uint32_t io_loop_back:1; uint32_t allow_pd:1; } flags; } rmt_rx_channel_config_t;
typedef struct { uint32_t signal_range_min_ns; uint32_t signal_range_max_ns; } rmt_receive_config_t;
static inline esp_err_t rmt_new_rx_channel(const rmt_rx_channel_config_t *c, rmt_channel_handle_t *h) { (void)c; if (h) *h = (rmt_channel_handle_t)2; return ESP_OK; }
static inline esp_err_t rmt_rx_register_event_callbacks(rmt_channel_handle_t h, const rmt_rx_event_callbacks_t *cb, void *u) { (void)h; (void)cb; (void)u; return ESP_OK; }
static inline esp_err_t rmt_receive(rmt_channel_handle_t h, void *b, size_t sz, const rmt_receive_config_t *c) { (void)h; (void)b; (void)sz; (void)c; return ESP_OK; }
