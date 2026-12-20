#ifndef BRUCEMOD_NATIVE_HAL_H
#define BRUCEMOD_NATIVE_HAL_H

#include "cardputer_shm.h"
#include "es8311_model.h"
#include "tca8418_model.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

bool native_hal_init(
    const char *shm_path,
    const char *sd_dir,
    const char *lfs_dir,
    bool adv_profile,
    size_t heap_limit_bytes
);
void native_hal_shutdown(void);
void native_hal_poll_shm_inputs(void);

CardputerShm *native_hal_get_shm(void);
Tca8418State *native_hal_get_tca8418(void);
Es8311State *native_hal_get_es8311(void);
bool native_hal_is_adv_profile(void);
const char *native_hal_get_sd_dir(void);
const char *native_hal_get_lfs_dir(void);

void native_hal_sync_tca8418_irq(void);
void native_hal_sync_es8311_flags(void);
void native_hal_set_gpio_ext_input(int pin, int level);
void native_hal_record_text(int x, int y, const char *text);
void native_hal_record_clear(void);
void native_hal_i2c_lock(void);
void native_hal_i2c_unlock(void);

#ifdef __cplusplus
}
#endif

#endif /* BRUCEMOD_NATIVE_HAL_H */
