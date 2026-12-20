#pragma once
#include "../Arduino.h"
#define PIN_FUNC_SELECT(PIN_NAME, FUNC) do {} while(0)
#define IO_MUX_GPIO0_REG 0
#define GPIO_ENABLE_REG 0
#define GPIO_ENABLE1_REG 1
#ifndef REG_READ
#define REG_READ(r) (0U)
#endif
static inline esp_err_t gpio_hold_en(gpio_num_t g) { (void)g; return ESP_OK; }
static inline esp_err_t gpio_hold_dis(gpio_num_t g) { (void)g; return ESP_OK; }
