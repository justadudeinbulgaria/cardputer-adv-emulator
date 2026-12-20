#ifndef CARDPUTER_SHM_H
#define CARDPUTER_SHM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CARDPUTER_SHM_MAGIC   0x43504144u /* 'CPAD' */
#define CARDPUTER_SHM_VERSION 1u
#define CARDPUTER_FB_WIDTH    240u
#define CARDPUTER_FB_HEIGHT   135u
#define CARDPUTER_FB_PIXELS   (CARDPUTER_FB_WIDTH * CARDPUTER_FB_HEIGHT)

#define CARDPUTER_PROFILE_ADV 0u
#define CARDPUTER_PROFILE_STD 1u

#define CARDPUTER_FLAG_SD_MOUNTED       (1u << 0)
#define CARDPUTER_FLAG_ES8311_SPKR_ON   (1u << 1)
#define CARDPUTER_FLAG_ES8311_MIC_ON    (1u << 2)
#define CARDPUTER_FLAG_TCA8418_IRQ_LOW  (1u << 3)

/* Radio packet kinds in radio_rx_ring / radio_tx_ring */
#define CARDPUTER_RADIO_WIFI_AP         0x01u
#define CARDPUTER_RADIO_WIFI_FRAME      0x02u
#define CARDPUTER_RADIO_BLE_ADV         0x10u
#define CARDPUTER_RADIO_BLE_CONN_CFG    0x11u
#define CARDPUTER_RADIO_BLE_TX_EVENT    0x12u

#define CARDPUTER_KEY_RING_SIZE         256u
#define CARDPUTER_SERIAL_TX_RING_SIZE   65536u
#define CARDPUTER_SERIAL_RX_RING_SIZE   4096u
#define CARDPUTER_GPS_RX_RING_SIZE      8192u
#define CARDPUTER_TEXT_RING_SIZE        65536u
#define CARDPUTER_RADIO_RING_SIZE       65536u

typedef struct CardputerKeyRing {
    volatile uint32_t head;
    volatile uint32_t tail;
    uint8_t data[CARDPUTER_KEY_RING_SIZE];
} CardputerKeyRing;

typedef struct CardputerSerialTxRing {
    volatile uint32_t head;
    volatile uint32_t tail;
    uint8_t data[CARDPUTER_SERIAL_TX_RING_SIZE];
} CardputerSerialTxRing;

typedef struct CardputerSerialRxRing {
    volatile uint32_t head;
    volatile uint32_t tail;
    uint8_t data[CARDPUTER_SERIAL_RX_RING_SIZE];
} CardputerSerialRxRing;

typedef struct CardputerGpsRxRing {
    volatile uint32_t head;
    volatile uint32_t tail;
    uint8_t data[CARDPUTER_GPS_RX_RING_SIZE];
} CardputerGpsRxRing;

typedef struct CardputerTextRing {
    volatile uint32_t head;
    volatile uint32_t tail;
    uint8_t data[CARDPUTER_TEXT_RING_SIZE];
} CardputerTextRing;

typedef struct CardputerRadioRing {
    volatile uint32_t head;
    volatile uint32_t tail;
    uint8_t data[CARDPUTER_RADIO_RING_SIZE];
} CardputerRadioRing;

typedef struct CardputerShm {
    uint32_t magic;
    uint32_t version;
    uint32_t width;
    uint32_t height;
    volatile uint64_t frame_seq;
    uint32_t profile;
    volatile uint32_t flags;
    volatile uint32_t free_heap;
    volatile uint32_t min_free_heap;
    volatile uint16_t battery_mv;
    volatile uint8_t backlight;
    volatile uint8_t gpio0_pressed;
    volatile uint32_t rgb_led_color;
    volatile uint32_t ir_tx_count;
    volatile uint32_t last_ir_code;
    uint8_t reserved[8];

    uint16_t fb_rgb565[CARDPUTER_FB_PIXELS];

    CardputerKeyRing key_ring;
    CardputerSerialTxRing serial_tx_ring;
    CardputerSerialRxRing serial_rx_ring;
    CardputerGpsRxRing gps_rx_ring;
    CardputerTextRing text_ring;
    CardputerRadioRing radio_rx_ring;
    CardputerRadioRing radio_tx_ring;
} CardputerShm;

static inline uint32_t cardputer_ring_write(
    volatile uint32_t *head,
    volatile uint32_t *tail,
    uint8_t *ring_buf,
    uint32_t cap,
    const uint8_t *src,
    uint32_t len
) {
    uint32_t h = *head;
    uint32_t t = *tail;
    uint32_t used = h - t;
    uint32_t avail = (used < cap) ? (cap - used) : 0u;
    uint32_t n = (len < avail) ? len : avail;
    for (uint32_t i = 0; i < n; ++i) {
        ring_buf[(h + i) & (cap - 1u)] = src[i];
    }
    __atomic_store_n(head, h + n, __ATOMIC_RELEASE);
    return n;
}

static inline uint32_t cardputer_ring_read(
    volatile uint32_t *head,
    volatile uint32_t *tail,
    const uint8_t *ring_buf,
    uint32_t cap,
    uint8_t *dst,
    uint32_t max_len
) {
    uint32_t h = __atomic_load_n(head, __ATOMIC_ACQUIRE);
    uint32_t t = *tail;
    uint32_t avail = h - t;
    if (avail > cap) {
        /* Producer wrapped or corrupted; clamp safely */
        t = h - cap;
        avail = cap;
    }
    uint32_t n = (max_len < avail) ? max_len : avail;
    for (uint32_t i = 0; i < n; ++i) {
        dst[i] = ring_buf[(t + i) & (cap - 1u)];
    }
    __atomic_store_n(tail, t + n, __ATOMIC_RELEASE);
    return n;
}

#ifdef __cplusplus
}
#endif

#endif /* CARDPUTER_SHM_H */
