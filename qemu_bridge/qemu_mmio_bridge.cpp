#ifdef CARDPUTER_QEMU_BRIDGE

#include "qemu_mmio_bridge.h"

#include <Arduino.h>
#include <globals.h>
#include <tftLogger.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <esp_wifi.h>
#include <esp_wifi_types.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <string.h>

namespace {

constexpr uint8_t kRadioWifiAp = 0x01;
constexpr uint8_t kRadioWifiFrame = 0x02;
constexpr uint8_t kRadioBleAdv = 0x10;
constexpr uint8_t kRadioBleConnCfg = 0x11;
constexpr uint8_t kRadioBleTxEvent = 0x12;

inline volatile uint32_t *mmio_reg(uint32_t offset) {
    return reinterpret_cast<volatile uint32_t *>(CARDPUTER_QEMU_BRIDGE_BASE + offset);
}

struct VirtualAp {
    uint8_t bssid[6];
    uint8_t channel;
    int8_t rssi;
    uint8_t auth;
    char ssid[33];
};

constexpr size_t kMaxVirtualAps = 32;
VirtualAp g_aps[kMaxVirtualAps];
size_t g_ap_count = 0;

wifi_promiscuous_cb_t g_promisc_cb = nullptr;
bool g_promisc_enabled = false;
int32_t g_ble_connect_rc = 0;
int32_t g_ble_estalled_remaining = 0;
uint32_t g_ble_adv_rx_count = 0;

bool g_task_started = false;
portMUX_TYPE g_bridge_mux = portMUX_INITIALIZER_UNLOCKED;

void write_text_line(const char *s, size_t len) {
    for (size_t i = 0; i < len; ++i) {
        *mmio_reg(CP_BRIDGE_REG_TEXT_CHAR) = static_cast<uint8_t>(s[i]);
    }
    *mmio_reg(CP_BRIDGE_REG_TEXT_CHAR) = '\n';
}

void handle_radio_packet(uint8_t kind, const uint8_t *buf, uint32_t len) {
    if (kind == kRadioWifiAp && len >= 10) {
        VirtualAp ap{};
        memcpy(ap.bssid, buf, 6);
        ap.channel = buf[6];
        ap.rssi = static_cast<int8_t>(buf[7]);
        ap.auth = buf[8];
        uint8_t slen = buf[9];
        if (slen > 32) slen = 32;
        if (10u + slen > len) slen = static_cast<uint8_t>(len - 10u);
        memcpy(ap.ssid, buf + 10, slen);
        ap.ssid[slen] = '\0';

        portENTER_CRITICAL(&g_bridge_mux);
        bool updated = false;
        for (size_t i = 0; i < g_ap_count; ++i) {
            if (memcmp(g_aps[i].bssid, ap.bssid, 6) == 0 && strcmp(g_aps[i].ssid, ap.ssid) == 0) {
                g_aps[i] = ap;
                updated = true;
                break;
            }
        }
        if (!updated && g_ap_count < kMaxVirtualAps) {
            g_aps[g_ap_count++] = ap;
        }
        portEXIT_CRITICAL(&g_bridge_mux);
    } else if (kind == kRadioWifiFrame && len > 0) {
        wifi_promiscuous_cb_t cb = nullptr;
        bool en = false;
        portENTER_CRITICAL(&g_bridge_mux);
        cb = g_promisc_cb;
        en = g_promisc_enabled;
        portEXIT_CRITICAL(&g_bridge_mux);

        if (en && cb != nullptr) {
            size_t alloc_sz = sizeof(wifi_promiscuous_pkt_t) + len;
            auto *pkt = static_cast<wifi_promiscuous_pkt_t *>(malloc(alloc_sz));
            if (pkt) {
                memset(pkt, 0, sizeof(wifi_promiscuous_pkt_t));
                pkt->rx_ctrl.rssi = -50;
                pkt->rx_ctrl.channel = 6;
                pkt->rx_ctrl.sig_len = len;
                memcpy(pkt->payload, buf, len);
                wifi_promiscuous_pkt_type_t ptype = WIFI_PKT_MGMT;
                uint8_t ftype = (buf[0] >> 2) & 0x03;
                if (ftype == 1) ptype = WIFI_PKT_CTRL;
                else if (ftype == 2) ptype = WIFI_PKT_DATA;
                cb(pkt, ptype);
                free(pkt);
            }
        }
    } else if (kind == kRadioBleAdv && len >= 10) {
        // QEMU bridge records virtual BLE MMIO FIFO receipt for transport diagnostics;
        // full NimBLE scan/L2CAP attack injection is exercised on the native ASan/UBSan tier.
        g_ble_adv_rx_count++;
        Serial.printf("QEMU_BRIDGE: rx ble_adv count=%lu\n", (unsigned long)g_ble_adv_rx_count);
    } else if (kind == kRadioBleConnCfg && len >= 8) {
        int32_t rc = 0, stalls = 0;
        memcpy(&rc, buf, 4);
        memcpy(&stalls, buf + 4, 4);
        portENTER_CRITICAL(&g_bridge_mux);
        g_ble_connect_rc = rc;
        g_ble_estalled_remaining = stalls;
        portEXIT_CRITICAL(&g_bridge_mux);
    }
}

void bridge_telemetry_task(void *) {
    for (;;) {
        qemu_bridge_publish_heap();
        qemu_bridge_pump_radio_rx();
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

} // namespace

extern "C" {

bool qemu_bridge_is_present(void) {
    return (*mmio_reg(CP_BRIDGE_REG_MAGIC) == CARDPUTER_QEMU_BRIDGE_MAGIC);
}

void qemu_bridge_publish_heap(void) {
    if (!qemu_bridge_is_present()) return;
    *mmio_reg(CP_BRIDGE_REG_FREE_HEAP) = esp_get_free_heap_size();
    *mmio_reg(CP_BRIDGE_REG_MIN_FREE_HEAP) = esp_get_minimum_free_heap_size();
}

void qemu_bridge_ensure_started(void) {
    if (g_task_started || !qemu_bridge_is_present()) return;
    if (xTaskGetSchedulerState() != taskSCHEDULER_RUNNING) return;
    g_task_started = true;
    qemu_bridge_publish_heap();
    xTaskCreate(bridge_telemetry_task, "qemu_bridge", 3072, nullptr, 1, nullptr);
}

void qemu_bridge_log_clear(void) {
    if (!qemu_bridge_is_present()) return;
    qemu_bridge_ensure_started();
    qemu_bridge_publish_heap();
    *mmio_reg(CP_BRIDGE_REG_TEXT_CLEAR) = 1u;
}

void qemu_bridge_log_text(const char *text, int32_t x, int32_t y, uint8_t size) {
    if (!text || !text[0] || !qemu_bridge_is_present()) return;
    qemu_bridge_ensure_started();
    qemu_bridge_publish_heap();

    char line[256];
    int n = snprintf(line, sizeof(line), "%d\t%d\t%u\t%s", (int)x, (int)y, (unsigned)size, text);
    if (n <= 0) return;
    size_t len = (static_cast<size_t>(n) < sizeof(line)) ? static_cast<size_t>(n) : (sizeof(line) - 1);
    for (size_t i = 0; i < len; ++i) {
        if (line[i] == '\n' || line[i] == '\r') line[i] = ' ';
    }
    write_text_line(line, len);
}

void qemu_bridge_emit_radio_tx(uint8_t kind, const uint8_t *payload, size_t len) {
    if (!qemu_bridge_is_present()) return;
    *mmio_reg(CP_BRIDGE_REG_RADIO_TX_BEGIN) = kind;
    for (size_t i = 0; i < len; ++i) {
        *mmio_reg(CP_BRIDGE_REG_RADIO_TX_BYTE) = payload[i];
    }
    *mmio_reg(CP_BRIDGE_REG_RADIO_TX_SEND) = 1u;
}

void qemu_bridge_pump_radio_rx(void) {
    if (!qemu_bridge_is_present()) return;
    static uint8_t pkt_buf[1024];
    for (int burst = 0; burst < 16; ++burst) {
        uint32_t st = *mmio_reg(CP_BRIDGE_REG_RADIO_RX_STAT);
        if ((st & (1u << 31)) == 0) break;
        uint8_t kind = static_cast<uint8_t>((st >> 16) & 0xFFu);
        uint32_t rem = st & 0xFFFFu;
        uint32_t n = (rem < sizeof(pkt_buf)) ? rem : static_cast<uint32_t>(sizeof(pkt_buf));
        for (uint32_t i = 0; i < n; ++i) {
            pkt_buf[i] = static_cast<uint8_t>(*mmio_reg(CP_BRIDGE_REG_RADIO_RX_BYTE) & 0xFFu);
        }
        *mmio_reg(CP_BRIDGE_REG_RADIO_RX_ACK) = 1u;
        handle_radio_packet(kind, pkt_buf, n);
    }
}

/* ==================== Linker --wrap Virtual WiFi Radio Hooks ==================== */

esp_err_t __real_esp_wifi_scan_start(const wifi_scan_config_t *config, bool block);
esp_err_t __wrap_esp_wifi_scan_start(const wifi_scan_config_t *config, bool block) {
    if (!qemu_bridge_is_present()) {
        return __real_esp_wifi_scan_start(config, block);
    }
    qemu_bridge_pump_radio_rx();
    return ESP_OK;
}

esp_err_t __real_esp_wifi_scan_get_ap_num(uint16_t *number);
esp_err_t __wrap_esp_wifi_scan_get_ap_num(uint16_t *number) {
    if (!qemu_bridge_is_present()) {
        return __real_esp_wifi_scan_get_ap_num(number);
    }
    qemu_bridge_pump_radio_rx();
    if (number) {
        portENTER_CRITICAL(&g_bridge_mux);
        *number = static_cast<uint16_t>(g_ap_count);
        portEXIT_CRITICAL(&g_bridge_mux);
    }
    return ESP_OK;
}

esp_err_t __real_esp_wifi_scan_get_ap_records(uint16_t *number, wifi_ap_record_t *ap_records);
esp_err_t __wrap_esp_wifi_scan_get_ap_records(uint16_t *number, wifi_ap_record_t *ap_records) {
    if (!qemu_bridge_is_present()) {
        return __real_esp_wifi_scan_get_ap_records(number, ap_records);
    }
    qemu_bridge_pump_radio_rx();
    if (!number || !ap_records) return ESP_ERR_INVALID_ARG;

    portENTER_CRITICAL(&g_bridge_mux);
    uint16_t copy_n = (*number < g_ap_count) ? *number : static_cast<uint16_t>(g_ap_count);
    for (uint16_t i = 0; i < copy_n; ++i) {
        memset(&ap_records[i], 0, sizeof(wifi_ap_record_t));
        memcpy(ap_records[i].bssid, g_aps[i].bssid, 6);
        strncpy(reinterpret_cast<char *>(ap_records[i].ssid), g_aps[i].ssid, sizeof(ap_records[i].ssid) - 1);
        ap_records[i].primary = g_aps[i].channel;
        ap_records[i].rssi = g_aps[i].rssi;
        ap_records[i].authmode = static_cast<wifi_auth_mode_t>(g_aps[i].auth);
    }
    *number = copy_n;
    portEXIT_CRITICAL(&g_bridge_mux);
    return ESP_OK;
}

esp_err_t __real_esp_wifi_set_promiscuous(bool en);
esp_err_t __wrap_esp_wifi_set_promiscuous(bool en) {
    if (!qemu_bridge_is_present()) {
        return __real_esp_wifi_set_promiscuous(en);
    }
    portENTER_CRITICAL(&g_bridge_mux);
    g_promisc_enabled = en;
    portEXIT_CRITICAL(&g_bridge_mux);
    return ESP_OK;
}

esp_err_t __real_esp_wifi_set_promiscuous_rx_cb(wifi_promiscuous_cb_t cb);
esp_err_t __wrap_esp_wifi_set_promiscuous_rx_cb(wifi_promiscuous_cb_t cb) {
    if (!qemu_bridge_is_present()) {
        return __real_esp_wifi_set_promiscuous_rx_cb(cb);
    }
    portENTER_CRITICAL(&g_bridge_mux);
    g_promisc_cb = cb;
    portEXIT_CRITICAL(&g_bridge_mux);
    return ESP_OK;
}

esp_err_t __real_esp_wifi_80211_tx(wifi_interface_t ifx, const void *buffer, int len, bool en_sys_seq);
esp_err_t __wrap_esp_wifi_80211_tx(wifi_interface_t ifx, const void *buffer, int len, bool en_sys_seq) {
    if (!qemu_bridge_is_present()) {
        return __real_esp_wifi_80211_tx(ifx, buffer, len, en_sys_seq);
    }
    if (buffer && len > 0) {
        size_t capped = (static_cast<size_t>(len) <= 512u) ? static_cast<size_t>(len) : 512u;
        qemu_bridge_emit_radio_tx(kRadioWifiFrame, static_cast<const uint8_t *>(buffer), capped);
    }
    return ESP_OK;
}

/* ==================== Linker --wrap Out-of-Tree tft_logger Text Hooks ==================== */

void __real__ZN10tft_logger10fillScreenEl(tft_logger *self, int32_t color);
void __wrap__ZN10tft_logger10fillScreenEl(tft_logger *self, int32_t color) {
    qemu_bridge_log_clear();
    __real__ZN10tft_logger10fillScreenEl(self, color);
}

int16_t __real__ZN10tft_logger10drawStringERK6Stringllh(tft_logger *self, const String &s, int32_t x, int32_t y, uint8_t font);
int16_t __wrap__ZN10tft_logger10drawStringERK6Stringllh(tft_logger *self, const String &s, int32_t x, int32_t y, uint8_t font) {
    qemu_bridge_log_text(s.c_str(), x, y, self ? self->getTextSize() : 1);
    return __real__ZN10tft_logger10drawStringERK6Stringllh(self, s, x, y, font);
}

int16_t __real__ZN10tft_logger16drawCentreStringERK6Stringllh(tft_logger *self, const String &s, int32_t x, int32_t y, uint8_t font);
int16_t __wrap__ZN10tft_logger16drawCentreStringERK6Stringllh(tft_logger *self, const String &s, int32_t x, int32_t y, uint8_t font) {
    qemu_bridge_log_text(s.c_str(), x, y, self ? self->getTextSize() : 1);
    return __real__ZN10tft_logger16drawCentreStringERK6Stringllh(self, s, x, y, font);
}

int16_t __real__ZN10tft_logger15drawRightStringERK6Stringllh(tft_logger *self, const String &s, int32_t x, int32_t y, uint8_t font);
int16_t __wrap__ZN10tft_logger15drawRightStringERK6Stringllh(tft_logger *self, const String &s, int32_t x, int32_t y, uint8_t font) {
    qemu_bridge_log_text(s.c_str(), x, y, self ? self->getTextSize() : 1);
    return __real__ZN10tft_logger15drawRightStringERK6Stringllh(self, s, x, y, font);
}

size_t __real__ZN5Print5printERK6String(Print *self, const String &s);
size_t __wrap__ZN5Print5printERK6String(Print *self, const String &s) {
    if (reinterpret_cast<const void *>(self) == reinterpret_cast<const void *>(&tft)) {
        qemu_bridge_log_text(s.c_str(), tft.getCursorX(), tft.getCursorY(), tft.getTextSize());
    }
    return __real__ZN5Print5printERK6String(self, s);
}

} // extern "C"

#endif /* CARDPUTER_QEMU_BRIDGE */
