#ifndef BRUCEMOD_HEAP_TRACKER_H
#define BRUCEMOD_HEAP_TRACKER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void native_heap_init(size_t total_bytes);
void native_heap_record_alloc(size_t bytes);
void native_heap_record_free(size_t bytes);
uint32_t native_heap_get_total(void);
uint32_t native_heap_get_free(void);
uint32_t native_heap_get_min_free(void);

uint32_t esp_get_free_heap_size(void);
uint32_t esp_get_minimum_free_heap_size(void);
bool psramInit(void);
bool psramFound(void);

#ifdef __cplusplus
}
#endif

#endif /* BRUCEMOD_HEAP_TRACKER_H */
