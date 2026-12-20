#include "heap_tracker.h"
#include "native_hal.h"
#include <atomic>

static std::atomic<size_t> g_heap_total{327680};
static std::atomic<size_t> g_heap_used{48 * 1024}; /* Baseline RTOS/static overhead */
static std::atomic<size_t> g_heap_peak{48 * 1024};

static void sync_shm_heap() {
    CardputerShm *shm = native_hal_get_shm();
    if (shm) {
        shm->free_heap = native_heap_get_free();
        shm->min_free_heap = native_heap_get_min_free();
    }
}

extern "C" void native_heap_init(size_t total_bytes) {
    size_t tot = total_bytes > 0 ? total_bytes : 327680;
    size_t base = tot > 65536 ? 32768 : 0;
    g_heap_total.store(tot);
    g_heap_used.store(base);
    g_heap_peak.store(base);
    sync_shm_heap();
}

extern "C" void native_heap_record_alloc(size_t bytes) {
    size_t used = g_heap_used.fetch_add(bytes) + bytes;
    size_t prev_peak = g_heap_peak.load();
    while (used > prev_peak && !g_heap_peak.compare_exchange_weak(prev_peak, used)) {}
    sync_shm_heap();
}

extern "C" void native_heap_record_free(size_t bytes) {
    size_t cur = g_heap_used.load();
    while (true) {
        size_t next = (cur > bytes) ? (cur - bytes) : 0;
        if (g_heap_used.compare_exchange_weak(cur, next)) break;
    }
    sync_shm_heap();
}

extern "C" uint32_t native_heap_get_total(void) {
    return (uint32_t)g_heap_total.load();
}

extern "C" uint32_t native_heap_get_free(void) {
    size_t tot = g_heap_total.load();
    size_t used = g_heap_used.load();
    return (used < tot) ? (uint32_t)(tot - used) : 0u;
}

extern "C" uint32_t native_heap_get_min_free(void) {
    size_t tot = g_heap_total.load();
    size_t peak = g_heap_peak.load();
    return (peak < tot) ? (uint32_t)(tot - peak) : 0u;
}

extern "C" uint32_t esp_get_free_heap_size(void) {
    return native_heap_get_free();
}

extern "C" uint32_t esp_get_minimum_free_heap_size(void) {
    return native_heap_get_min_free();
}

extern "C" bool psramInit(void) {
    return false; /* Cardputer / Cardputer ADV StampS3 has 0 PSRAM */
}

extern "C" bool psramFound(void) {
    return false;
}
