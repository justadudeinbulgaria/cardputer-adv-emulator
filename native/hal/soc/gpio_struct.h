#pragma once
#include <stdint.h>
typedef struct { uint32_t out; uint32_t out_w1ts; uint32_t out_w1tc; uint32_t out1; uint32_t in; uint32_t in1; } gpio_dev_t;
static gpio_dev_t GPIO;
