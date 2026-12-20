#ifndef BRUCEMOD_ESP_IDF_SHIMS_H
#define BRUCEMOD_ESP_IDF_SHIMS_H

#include "Arduino.h"
#include "heap_tracker.h"
#include <cstdlib>

#ifdef __cplusplus
extern "C" {
#endif

typedef int esp_err_t;
#define ESP_OK                  0
#define ESP_FAIL                (-1)
#define ESP_ERR_NO_MEM          0x101
#define ESP_ERR_INVALID_ARG     0x102
#define ESP_ERR_INVALID_STATE   0x103
#define ESP_ERR_INVALID_SIZE    0x104
#define ESP_ERR_NOT_FOUND       0x105
#define ESP_ERR_NOT_SUPPORTED   0x106
#define ESP_ERR_TIMEOUT         0x107
#define ESP_ERR_WIFI_IF         0x3004
#define ESP_ERR_NVS_NO_FREE_PAGES     0x1100
#define ESP_ERR_NVS_NEW_VERSION_FOUND 0x1110

#define ESP_IDF_VERSION_VAL(major, minor, patch) (((major) << 16) | ((minor) << 8) | (patch))
#define ESP_IDF_VERSION ESP_IDF_VERSION_VAL(5, 5, 0)

typedef struct {
    size_t total_free_bytes;
    size_t total_allocated_bytes;
    size_t largest_free_block;
    size_t minimum_free_bytes;
    size_t allocated_blocks;
    size_t free_blocks;
    size_t total_blocks;
} multi_heap_info_t;

static inline void heap_caps_get_info(multi_heap_info_t *info, uint32_t caps) {
    if (!info) return;
    memset(info, 0, sizeof(*info));
    if (!(caps & (1 << 10))) {
        info->total_free_bytes = native_heap_get_free();
        info->largest_free_block = native_heap_get_free();
        info->minimum_free_bytes = native_heap_get_min_free();
        info->total_allocated_bytes = native_heap_get_total() - info->total_free_bytes;
    }
}

/* ESP-NOW types & stubs */
typedef enum {
    ESP_NOW_SEND_SUCCESS = 0,
    ESP_NOW_SEND_FAIL
} esp_now_send_status_t;

typedef struct {
    uint8_t *src_addr;
    uint8_t *des_addr;
    void *rx_ctrl;
} esp_now_recv_info_t;

typedef struct {
    uint8_t *des_addr;
    uint8_t *src_addr;
} wifi_tx_info_t;

typedef struct {
    uint8_t peer_addr[6];
    uint8_t lmk[16];
    uint8_t channel;
    int ifidx;
    bool encrypt;
    void *priv;
} esp_now_peer_info_t;

typedef void (*esp_now_recv_cb_t)(const esp_now_recv_info_t *esp_now_info, const uint8_t *data, int data_len);
typedef void (*esp_now_send_cb_t)(const wifi_tx_info_t *tx_info, esp_now_send_status_t status);

static inline esp_err_t esp_now_init(void) { return ESP_OK; }
static inline esp_err_t esp_now_deinit(void) { return ESP_OK; }
static inline esp_err_t esp_now_register_recv_cb(esp_now_recv_cb_t cb) { (void)cb; return ESP_OK; }
static inline esp_err_t esp_now_unregister_recv_cb(void) { return ESP_OK; }
static inline esp_err_t esp_now_register_send_cb(esp_now_send_cb_t cb) { (void)cb; return ESP_OK; }
static inline esp_err_t esp_now_unregister_send_cb(void) { return ESP_OK; }
static inline esp_err_t esp_now_add_peer(const esp_now_peer_info_t *peer) { (void)peer; return ESP_OK; }
static inline esp_err_t esp_now_del_peer(const uint8_t *peer_addr) { (void)peer_addr; return ESP_OK; }
static inline bool esp_now_is_peer_exist(const uint8_t *peer_addr) { (void)peer_addr; return false; }
static inline esp_err_t esp_now_send(const uint8_t *peer_addr, const uint8_t *data, size_t len) {
    (void)peer_addr; (void)data; (void)len;
    return ESP_OK;
}

typedef int network_event_handle_t;
#define ESP_BLE_PWR_TYPE_ADV 4
static inline esp_err_t esp_ble_tx_power_set(int power_type, int power_level) { (void)power_type; (void)power_level; return ESP_OK; }

enum {
    ARDUINO_USB_STARTED_EVENT = 0,
    ARDUINO_USB_STOPPED_EVENT,
    ARDUINO_USB_SUSPEND_EVENT,
    ARDUINO_USB_RESUME_EVENT
};
static const char *const ARDUINO_USB_EVENTS = "ARDUINO_USB_EVENTS";
static const char *const WIFI_EVENT = "WIFI_EVENT";
static const char *const IP_EVENT = "IP_EVENT";
enum {
    WIFI_EVENT_WIFI_READY = 0,
    WIFI_EVENT_SCAN_DONE,
    WIFI_EVENT_STA_START,
    WIFI_EVENT_STA_STOP,
    WIFI_EVENT_STA_CONNECTED,
    WIFI_EVENT_STA_DISCONNECTED,
    WIFI_EVENT_AP_START,
    WIFI_EVENT_AP_STOP,
    WIFI_EVENT_AP_STACONNECTED,
    WIFI_EVENT_AP_STADISCONNECTED
};
enum {
    IP_EVENT_STA_GOT_IP = 0,
    IP_EVENT_AP_STAIPASSIGNED = 2
};

#define ESP_ERROR_CHECK(x)           do { (void)(x); } while (0)
#define ESP_ERROR_CHECK_WITHOUT_ABORT(x) ((esp_err_t)(x))
static inline const char *esp_err_to_name(esp_err_t code) {
    return (code == ESP_OK) ? "ESP_OK" : "ESP_ERR";
}

/* Heap caps */
#define MALLOC_CAP_EXEC         (1 << 0)
#define MALLOC_CAP_32BIT        (1 << 1)
#define MALLOC_CAP_8BIT         (1 << 2)
#define MALLOC_CAP_DMA          (1 << 3)
#define MALLOC_CAP_SPIRAM       (1 << 10)
#define MALLOC_CAP_INTERNAL     (1 << 11)
#define MALLOC_CAP_DEFAULT      (1 << 12)

static inline void *heap_caps_malloc(size_t size, uint32_t caps) {
    if (caps & MALLOC_CAP_SPIRAM) return nullptr; /* 0 PSRAM on Cardputer */
    return malloc(size);
}
static inline void *heap_caps_calloc(size_t n, size_t size, uint32_t caps) {
    if (caps & MALLOC_CAP_SPIRAM) return nullptr;
    return calloc(n, size);
}
static inline void *heap_caps_realloc(void *ptr, size_t size, uint32_t caps) {
    if (caps & MALLOC_CAP_SPIRAM) return nullptr;
    return realloc(ptr, size);
}
static inline void heap_caps_free(void *ptr) { free(ptr); }
static inline size_t heap_caps_get_free_size(uint32_t caps) {
    if (caps & MALLOC_CAP_SPIRAM) return 0;
    return native_heap_get_free();
}
static inline size_t heap_caps_get_total_size(uint32_t caps) {
    if (caps & MALLOC_CAP_SPIRAM) return 0;
    return native_heap_get_total();
}
static inline size_t heap_caps_get_largest_free_block(uint32_t caps) {
    if (caps & MALLOC_CAP_SPIRAM) return 0;
    return native_heap_get_free();
}
static inline size_t heap_caps_get_minimum_free_size(uint32_t caps) {
    if (caps & MALLOC_CAP_SPIRAM) return 0;
    return native_heap_get_min_free();
}
static inline void *ps_malloc(size_t size) { (void)size; return nullptr; }
static inline void *ps_calloc(size_t n, size_t size) { (void)n; (void)size; return nullptr; }
static inline void *ps_realloc(void *ptr, size_t size) { (void)ptr; (void)size; return nullptr; }

/* Timer & WDT */
static inline int64_t esp_timer_get_time(void) { return (int64_t)micros(); }
static inline esp_err_t esp_task_wdt_init(uint32_t timeout, bool panic) { (void)timeout; (void)panic; return ESP_OK; }
static inline esp_err_t esp_task_wdt_add(TaskHandle_t handle) { (void)handle; return ESP_OK; }
static inline esp_err_t esp_task_wdt_delete(TaskHandle_t handle) { (void)handle; return ESP_OK; }
static inline esp_err_t esp_task_wdt_reset(void) { return ESP_OK; }

/* Random, MAC, Chip Info */
static inline uint32_t esp_random(void) { return (uint32_t)rand(); }
static inline void esp_fill_random(void *buf, size_t len) {
    uint8_t *p = (uint8_t *)buf;
    for (size_t i = 0; i < len; ++i) p[i] = (uint8_t)(rand() & 0xFF);
}
static inline void esp_restart(void) {}

typedef enum {
    ESP_MAC_WIFI_STA = 0,
    ESP_MAC_WIFI_SOFTAP,
    ESP_MAC_BT,
    ESP_MAC_ETH,
    ESP_MAC_BASE
} esp_mac_type_t;

static inline esp_err_t esp_read_mac(uint8_t *mac, esp_mac_type_t type) {
    if (!mac) return ESP_ERR_INVALID_ARG;
    const uint8_t base[6] = {0xAA, 0xBB, 0xCC, 0x11, 0x22, (uint8_t)(0x33 + (int)type)};
    memcpy(mac, base, 6);
    return ESP_OK;
}
static inline esp_err_t esp_efuse_mac_get_default(uint8_t *mac) { return esp_read_mac(mac, ESP_MAC_WIFI_STA); }
static inline esp_err_t esp_base_mac_addr_set(const uint8_t *mac) { (void)mac; return ESP_OK; }

typedef enum {
    CHIP_ESP32 = 1,
    CHIP_ESP32S2 = 2,
    CHIP_ESP32S3 = 9,
    CHIP_ESP32C3 = 5,
    CHIP_ESP32C5 = 23
} esp_chip_model_t;

typedef struct {
    esp_chip_model_t model;
    uint32_t features;
    uint16_t revision;
    uint8_t cores;
} esp_chip_info_t;

#define CHIP_FEATURE_WIFI_BGN (1UL << 1)
#define CHIP_FEATURE_BLE      (1UL << 4)
#define CHIP_FEATURE_EMB_FLASH (1UL << 0)
#define CHIP_FEATURE_EMB_PSRAM (1UL << 6)

static inline void esp_chip_info(esp_chip_info_t *out_info) {
    if (!out_info) return;
    out_info->model = CHIP_ESP32S3;
    out_info->features = CHIP_FEATURE_WIFI_BGN | CHIP_FEATURE_BLE;
    out_info->revision = 2;
    out_info->cores = 2;
}

/* CRC32 */
static inline uint32_t esp_rom_crc32_le(uint32_t crc, const uint8_t *buf, uint32_t len) {
    crc = ~crc;
    for (uint32_t i = 0; i < len; ++i) {
        crc ^= buf[i];
        for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (-(crc & 1u)));
    }
    return ~crc;
}

/* Partition table matching custom_8Mb.csv */
typedef enum {
    ESP_PARTITION_TYPE_APP = 0x00,
    ESP_PARTITION_TYPE_DATA = 0x01,
    ESP_PARTITION_TYPE_ANY = 0xff,
} esp_partition_type_t;

typedef enum {
    ESP_PARTITION_SUBTYPE_APP_FACTORY = 0x00,
    ESP_PARTITION_SUBTYPE_APP_OTA_MIN = 0x10,
    ESP_PARTITION_SUBTYPE_APP_OTA_0 = 0x10,
    ESP_PARTITION_SUBTYPE_APP_OTA_1 = 0x11,
    ESP_PARTITION_SUBTYPE_DATA_OTA = 0x00,
    ESP_PARTITION_SUBTYPE_DATA_NVS = 0x02,
    ESP_PARTITION_SUBTYPE_DATA_COREDUMP = 0x03,
    ESP_PARTITION_SUBTYPE_DATA_ESPHTTPD = 0x80,
    ESP_PARTITION_SUBTYPE_DATA_FAT = 0x81,
    ESP_PARTITION_SUBTYPE_DATA_SPIFFS = 0x82,
    ESP_PARTITION_SUBTYPE_DATA_LITTLEFS = 0x83,
    ESP_PARTITION_SUBTYPE_ANY = 0xff,
} esp_partition_subtype_t;

typedef struct {
    esp_partition_type_t type;
    esp_partition_subtype_t subtype;
    uint32_t address;
    uint32_t size;
    char label[17];
    bool encrypted;
} esp_partition_t;

typedef const void *esp_partition_iterator_t;

const esp_partition_iterator_t esp_partition_find(esp_partition_type_t type, esp_partition_subtype_t subtype, const char *label);
const esp_partition_t *esp_partition_get(esp_partition_iterator_t iterator);
esp_partition_iterator_t esp_partition_next(esp_partition_iterator_t iterator);
void esp_partition_iterator_release(esp_partition_iterator_t iterator);
const esp_partition_t *esp_partition_find_first(esp_partition_type_t type, esp_partition_subtype_t subtype, const char *label);
const esp_partition_t *esp_ota_get_running_partition(void);
const esp_partition_t *esp_ota_get_next_update_partition(const esp_partition_t *start_from);

/* NVS & Event & Netif */
static inline esp_err_t nvs_flash_init(void) { return ESP_OK; }
static inline esp_err_t nvs_flash_erase(void) { return ESP_OK; }

typedef const char *esp_event_base_t;
typedef void (*esp_event_handler_t)(void *event_handler_arg, esp_event_base_t event_base, int32_t event_id, void *event_data);
typedef void *esp_event_handler_instance_t;
static inline esp_err_t esp_event_loop_create_default(void) { return ESP_OK; }
static inline esp_err_t esp_event_handler_register(esp_event_base_t b, int32_t id, esp_event_handler_t h, void *arg) {
    (void)b; (void)id; (void)h; (void)arg; return ESP_OK;
}
static inline esp_err_t esp_event_handler_instance_register(esp_event_base_t b, int32_t id, esp_event_handler_t h, void *arg, esp_event_handler_instance_t *inst) {
    (void)b; (void)id; (void)h; (void)arg; if (inst) *inst = nullptr; return ESP_OK;
}
static inline esp_err_t esp_event_handler_unregister(esp_event_base_t b, int32_t id, esp_event_handler_t h) {
    (void)b; (void)id; (void)h; return ESP_OK;
}

typedef struct esp_netif_obj esp_netif_t;
typedef struct {
    struct { uint32_t addr; } ip, netmask, gw;
} esp_netif_ip_info_t;
static inline esp_err_t esp_netif_init(void) { return ESP_OK; }
static inline esp_netif_t *esp_netif_create_default_wifi_sta(void) { return (esp_netif_t *)0x1; }
static inline esp_netif_t *esp_netif_create_default_wifi_ap(void) { return (esp_netif_t *)0x2; }
static inline esp_netif_t *esp_netif_get_handle_from_ifkey(const char *key) { (void)key; return (esp_netif_t *)0x1; }
static inline esp_err_t esp_netif_get_ip_info(esp_netif_t *netif, esp_netif_ip_info_t *ip_info) {
    (void)netif;
    if (ip_info) memset(ip_info, 0, sizeof(*ip_info));
    return ESP_OK;
}

#define ESP_LOGI(tag, fmt, ...) do { (void)(tag); } while (0)
#define ESP_LOGW(tag, fmt, ...) do { (void)(tag); } while (0)
#define ESP_LOGE(tag, fmt, ...) do { (void)(tag); } while (0)
#define ESP_LOGD(tag, fmt, ...) do { (void)(tag); } while (0)
#define ESP_LOGV(tag, fmt, ...) do { (void)(tag); } while (0)

#ifdef __cplusplus
}
#endif

#endif /* BRUCEMOD_ESP_IDF_SHIMS_H */
