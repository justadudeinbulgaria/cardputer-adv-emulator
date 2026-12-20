/**
 * Emscripten WebAssembly Entrypoint & Zero-Reentrancy JS Bridge for `brucemod.wasm`.
 *
 * CRITICAL ASYNCIFY INVARIANT:
 * While `emscripten_sleep()` is suspended, `onmessage` in the Web Worker queues commands in pure JS arrays
 * (`Module._ioQueue`) without re-entering WASM. Every ~14 ms in Normal WASM execution state,
 * `on_scheduler_tick()` calls `wasm_js_pump_io()` to drain queued keys/serial/SD files/radio packets
 * and post updated 240x135 RGB565 frames + serial TX + telemetry to the main UI thread!
 */

#include "Arduino.h"
#include "native_hal.h"

#include <emscripten.h>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>

extern void setup();
extern void loop();
extern "C" void wasm_freertos_run_scheduler(void (*on_frame_tick)(void));

namespace {

char g_tele_buf[384];
char g_ser_drain_buf[4096];

void arduino_loop_fiber(void *) {
    setup();
    while (true) {
        loop();
        vTaskDelay(pdMS_TO_TICKS(1));
    }
}

} // namespace

extern "C" {

EMSCRIPTEN_KEEPALIVE void emu_wasm_push_key(uint8_t raw_code, int pressed) {
    CardputerShm *shm = native_hal_get_shm();
    if (!shm) return;
    uint8_t ev = (raw_code & 0x7Fu) | (pressed ? 0x80u : 0x00u);
    cardputer_ring_write(
        &shm->key_ring.head, &shm->key_ring.tail, shm->key_ring.data, CARDPUTER_KEY_RING_SIZE, &ev, 1
    );
}

EMSCRIPTEN_KEEPALIVE void emu_wasm_set_g0(int pressed) {
    CardputerShm *shm = native_hal_get_shm();
    if (shm) shm->gpio0_pressed = pressed ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE void emu_wasm_serial_write(const char *s, int len) {
    CardputerShm *shm = native_hal_get_shm();
    if (!shm || !s || len <= 0) return;
    cardputer_ring_write(
        &shm->serial_rx_ring.head,
        &shm->serial_rx_ring.tail,
        shm->serial_rx_ring.data,
        CARDPUTER_SERIAL_RX_RING_SIZE,
        reinterpret_cast<const uint8_t *>(s),
        (uint32_t)len
    );
}

EMSCRIPTEN_KEEPALIVE void emu_wasm_set_battery_mv(int mv) {
    CardputerShm *shm = native_hal_get_shm();
    if (shm) {
        if (mv < 0) mv = 0;
        if (mv > 5000) mv = 5000;
        shm->battery_mv = (uint16_t)mv;
    }
}

EMSCRIPTEN_KEEPALIVE void emu_wasm_inject_radio(int kind, const uint8_t *payload, int len) {
    CardputerShm *shm = native_hal_get_shm();
    if (!shm || len < 0 || len > 1024) return;
    uint16_t plen = (uint16_t)(1 + len);
    uint8_t hdr[3] = {(uint8_t)(plen & 0xFFu), (uint8_t)(plen >> 8), (uint8_t)(kind & 0xFF)};
    cardputer_ring_write(
        &shm->radio_rx_ring.head, &shm->radio_rx_ring.tail, shm->radio_rx_ring.data, CARDPUTER_RADIO_RING_SIZE, hdr, 3
    );
    if (payload && len > 0) {
        cardputer_ring_write(
            &shm->radio_rx_ring.head,
            &shm->radio_rx_ring.tail,
            shm->radio_rx_ring.data,
            CARDPUTER_RADIO_RING_SIZE,
            payload,
            (uint32_t)len
        );
    }
}

EM_JS(void, wasm_js_pump_io, (uint32_t fb_byte_off, uint32_t frame_seq, const char *ser_ptr, int ser_len, const char *tele_ptr), {
    if (typeof Module._onSchedulerTick === "function") {
        Module._onSchedulerTick(fb_byte_off, frame_seq, ser_ptr, ser_len, tele_ptr);
    }
});

static void on_scheduler_tick(void) {
    CardputerShm *shm = native_hal_get_shm();
    if (!shm) return;

    uint32_t n_ser = cardputer_ring_read(
        &shm->serial_tx_ring.head,
        &shm->serial_tx_ring.tail,
        shm->serial_tx_ring.data,
        CARDPUTER_SERIAL_TX_RING_SIZE,
        reinterpret_cast<uint8_t *>(g_ser_drain_buf),
        sizeof(g_ser_drain_buf) - 1
    );
    g_ser_drain_buf[n_ser] = '\0';

    snprintf(
        g_tele_buf,
        sizeof(g_tele_buf),
        "{\"driver\":\"brucemod.wasm (60 FPS Preview)\",\"free_heap\":%u,\"min_free_heap\":%u,"
        "\"battery_mv\":%u,\"rgb_led\":%u,\"sd_mounted\":%s,\"speaker_on\":%s,\"mic_on\":%s}",
        (unsigned)shm->free_heap,
        (unsigned)shm->min_free_heap,
        (unsigned)shm->battery_mv,
        (unsigned)shm->rgb_led_color,
        (shm->flags & CARDPUTER_FLAG_SD_MOUNTED) ? "true" : "false",
        (shm->flags & CARDPUTER_FLAG_ES8311_SPKR_ON) ? "true" : "false",
        (shm->flags & CARDPUTER_FLAG_ES8311_MIC_ON) ? "true" : "false"
    );

    wasm_js_pump_io(
        (uint32_t)(uintptr_t)shm->fb_rgb565,
        (uint32_t)shm->frame_seq,
        g_ser_drain_buf,
        (int)n_ser,
        g_tele_buf
    );
}

EMSCRIPTEN_KEEPALIVE int emu_wasm_start(int adv_profile, int mount_sd) {
    mkdir("/sd", 0777);
    mkdir("/lfs", 0777);
    if (!native_hal_init("__in_memory__", mount_sd ? "/sd" : nullptr, "/lfs", adv_profile != 0, 327680)) {
        return -1;
    }
    TaskHandle_t h = nullptr;
    xTaskCreatePinnedToCore(arduino_loop_fiber, "loopTask", 16384, nullptr, 2, &h, 1);
    wasm_freertos_run_scheduler(on_scheduler_tick);
    return 0;
}

} // extern "C"
