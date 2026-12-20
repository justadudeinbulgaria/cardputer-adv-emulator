#ifndef BRUCEMOD_DRIVER_GPIO_H
#define BRUCEMOD_DRIVER_GPIO_H

#include "../Arduino.h"

#ifdef __cplusplus
extern "C" {
#endif

#define GPIO_MODE_INPUT           1
#define GPIO_MODE_OUTPUT          2
#define GPIO_MODE_INPUT_OUTPUT    3
#define GPIO_PULLUP_ONLY          0
#define GPIO_PULLDOWN_ONLY        1
#define GPIO_PULLUP_PULLDOWN      2
#define GPIO_FLOATING             3

int gpio_set_level(gpio_num_t gpio_num, uint32_t level);
int gpio_get_level(gpio_num_t gpio_num);
int gpio_reset_pin(gpio_num_t gpio_num);
int gpio_set_direction(gpio_num_t gpio_num, int mode);
int gpio_set_pull_mode(gpio_num_t gpio_num, int pull);

#ifdef __cplusplus
}
#endif

#endif /* BRUCEMOD_DRIVER_GPIO_H */
