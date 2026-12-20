#include "Arduino.h"
#include "NimBLEDevice.h"
#include "WiFi.h"
#include "esp_idf_shims.h"
#include "esp_wifi.h"
#include "host/ble_l2cap.h"
#include "native_hal.h"
#include "os/os_mbuf.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <sys/time.h>
#include <vector>

namespace brucemod_native_radio {

struct MockWifiAp {
    uint8_t bssid[6]{};
    uint8_t channel = 6;
    int8_t rssi = -50;
    uint8_t authmode = 3;
    char ssid[33]{};
};

struct MockBleAdv {
    uint8_t mac[6]{};
    int8_t rssi = -55;
    std::vector<uint8_t> name;
    std::vector<uint8_t> mfg;
    std::vector<uint8_t> raw_ad;
};

static std::mutex g_radio_mtx;
static std::vector<MockWifiAp> g_wifi_aps;
static std::vector<std::vector<uint8_t>> g_wifi_frames;
static std::vector<MockBleAdv> g_ble_advs;
static int g_ble_connect_rc = 0;
static int g_ble_estalled_remaining = 0;
static wifi_promiscuous_cb_t g_promisc_cb = nullptr;
static bool g_promisc_en = false;

static void pump_promiscuous_frames() {
    std::vector<std::vector<uint8_t>> batch;
    wifi_promiscuous_cb_t cb = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_radio_mtx);
        if (!g_promisc_en || !g_promisc_cb || g_wifi_frames.empty()) return;
        cb = g_promisc_cb;
        batch = std::move(g_wifi_frames);
        g_wifi_frames.clear();
    }
    for (const auto &frame : batch) {
        std::vector<uint8_t> buf(sizeof(wifi_promiscuous_pkt_t) + frame.size(), 0);
        auto *pkt = reinterpret_cast<wifi_promiscuous_pkt_t *>(buf.data());
        pkt->rx_ctrl.rssi = -45;
        pkt->rx_ctrl.channel = 6;
        pkt->rx_ctrl.sig_len = (unsigned)frame.size();
        if (!frame.empty()) memcpy(pkt->payload, frame.data(), frame.size());
        cb(pkt, WIFI_PKT_MGMT);
    }
}

void drain_shm_radio_packets() {
    CardputerShm *shm = native_hal_get_shm();
    if (!shm) return;
    uint8_t hdr[3];
    while (true) {
        uint32_t h = __atomic_load_n(&shm->radio_rx_ring.head, __ATOMIC_ACQUIRE);
        uint32_t t = shm->radio_rx_ring.tail;
        uint32_t avail = h - t;
        if (avail < 3) break;
        for (int i = 0; i < 3; ++i) {
            hdr[i] = shm->radio_rx_ring.data[(t + (uint32_t)i) & (CARDPUTER_RADIO_RING_SIZE - 1u)];
        }
        uint16_t plen = (uint16_t)(hdr[0] | ((uint16_t)hdr[1] << 8));
        if (plen < 1 || avail < (uint32_t)(2 + plen)) break;
        uint8_t kind = hdr[2];
        std::vector<uint8_t> body(plen - 1);
        for (size_t i = 0; i < body.size(); ++i) {
            body[i] = shm->radio_rx_ring.data[(t + 3u + (uint32_t)i) & (CARDPUTER_RADIO_RING_SIZE - 1u)];
        }
        __atomic_store_n(&shm->radio_rx_ring.tail, t + 2u + plen, __ATOMIC_RELEASE);

        std::lock_guard<std::mutex> lk(g_radio_mtx);
        if (kind == CARDPUTER_RADIO_WIFI_AP && body.size() >= 10) {
            MockWifiAp ap{};
            memcpy(ap.bssid, body.data(), 6);
            ap.channel = body[6];
            ap.rssi = (int8_t)body[7];
            ap.authmode = body[8];
            uint8_t slen = std::min<uint8_t>(body[9], 32);
            if (10u + slen <= body.size()) memcpy(ap.ssid, body.data() + 10, slen);
            ap.ssid[slen] = '\0';
            g_wifi_aps.push_back(ap);
        } else if (kind == CARDPUTER_RADIO_WIFI_FRAME) {
            g_wifi_frames.push_back(std::move(body));
        } else if (kind == CARDPUTER_RADIO_BLE_ADV && body.size() >= 10) {
            MockBleAdv adv{};
            memcpy(adv.mac, body.data(), 6);
            adv.rssi = (int8_t)body[6];
            uint8_t nlen = body[7], mlen = body[8], rlen = body[9];
            size_t pos = 10;
            if (pos + nlen <= body.size()) {
                adv.name.assign(body.begin() + (ptrdiff_t)pos, body.begin() + (ptrdiff_t)(pos + nlen));
                pos += nlen;
            }
            if (pos + mlen <= body.size()) {
                adv.mfg.assign(body.begin() + (ptrdiff_t)pos, body.begin() + (ptrdiff_t)(pos + mlen));
                pos += mlen;
            }
            if (pos + rlen <= body.size()) {
                adv.raw_ad.assign(body.begin() + (ptrdiff_t)pos, body.begin() + (ptrdiff_t)(pos + rlen));
            }
            g_ble_advs.push_back(std::move(adv));
        } else if (kind == CARDPUTER_RADIO_BLE_CONN_CFG && body.size() >= 8) {
            memcpy(&g_ble_connect_rc, body.data(), 4);
            memcpy(&g_ble_estalled_remaining, body.data() + 4, 4);
        }
    }
    pump_promiscuous_frames();
}

void emit_radio_tx_event(uint8_t subkind, const uint8_t *payload, uint16_t len) {
    CardputerShm *shm = native_hal_get_shm();
    if (!shm) return;
    uint16_t plen = (uint16_t)(2 + len);
    std::vector<uint8_t> pkt(2 + plen);
    pkt[0] = (uint8_t)(plen & 0xFFu);
    pkt[1] = (uint8_t)(plen >> 8);
    pkt[2] = CARDPUTER_RADIO_BLE_TX_EVENT;
    pkt[3] = subkind;
    if (payload && len > 0) memcpy(pkt.data() + 4, payload, len);
    cardputer_ring_write(
        &shm->radio_tx_ring.head,
        &shm->radio_tx_ring.tail,
        shm->radio_tx_ring.data,
        CARDPUTER_RADIO_RING_SIZE,
        pkt.data(),
        (uint32_t)pkt.size()
    );
}

} // namespace brucemod_native_radio

/* ---------------- ESP Partition Table (custom_8Mb.csv) ---------------- */

namespace {
static const esp_partition_t kCardputerPartitions[] = {
    {ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS, 0x9000, 0x6000, "nvs", false},
    {ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_0, 0x10000, 0x4E0000, "app0", false},
    {ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, 0x4F0000, 0x300000, "spiffs", false},
    {ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_COREDUMP, 0x7F0000, 0x10000, "coredump", false},
};

struct PartIter {
    std::vector<const esp_partition_t *> matches;
    size_t idx = 0;
};
} // namespace

extern "C" const esp_partition_iterator_t esp_partition_find(
    esp_partition_type_t type, esp_partition_subtype_t subtype, const char *label
) {
    auto *it = new PartIter();
    for (const auto &p : kCardputerPartitions) {
        if (type != ESP_PARTITION_TYPE_ANY && p.type != type) continue;
        if (subtype != ESP_PARTITION_SUBTYPE_ANY && p.subtype != subtype) continue;
        if (label && strcmp(p.label, label) != 0) continue;
        it->matches.push_back(&p);
    }
    if (it->matches.empty()) {
        delete it;
        return nullptr;
    }
    return static_cast<esp_partition_iterator_t>(it);
}

extern "C" const esp_partition_t *esp_partition_get(esp_partition_iterator_t iterator) {
    auto *it = static_cast<const PartIter *>(iterator);
    if (!it || it->idx >= it->matches.size()) return nullptr;
    return it->matches[it->idx];
}

extern "C" esp_partition_iterator_t esp_partition_next(esp_partition_iterator_t iterator) {
    auto *it = static_cast<PartIter *>(const_cast<void *>(iterator));
    if (!it) return nullptr;
    it->idx++;
    if (it->idx >= it->matches.size()) {
        delete it;
        return nullptr;
    }
    return static_cast<esp_partition_iterator_t>(it);
}

extern "C" void esp_partition_iterator_release(esp_partition_iterator_t iterator) {
    delete static_cast<PartIter *>(const_cast<void *>(iterator));
}

extern "C" const esp_partition_t *esp_partition_find_first(
    esp_partition_type_t type, esp_partition_subtype_t subtype, const char *label
) {
    auto it = esp_partition_find(type, subtype, label);
    if (!it) return nullptr;
    const esp_partition_t *p = esp_partition_get(it);
    esp_partition_iterator_release(it);
    return p;
}

extern "C" const esp_partition_t *esp_ota_get_running_partition(void) {
    return &kCardputerPartitions[1];
}

extern "C" const esp_partition_t *esp_ota_get_next_update_partition(const esp_partition_t *start_from) {
    (void)start_from;
    return &kCardputerPartitions[1];
}

/* ---------------- esp_wifi & WiFiClass ---------------- */

namespace {
static wifi_mode_t g_wifi_mode = WIFI_MODE_NULL;
static uint8_t g_wifi_chan = 1;
static int8_t g_wifi_tx_pwr = 80;
static wifi_country_t g_wifi_country = {"US", 1, 14, 20, WIFI_COUNTRY_POLICY_MANUAL};
static uint8_t g_sta_mac[6] = {0xAA, 0xBB, 0xCC, 0x11, 0x22, 0x33};
static uint8_t g_ap_mac[6] = {0xAA, 0xBB, 0xCC, 0x11, 0x22, 0x34};
static wl_status_t g_wl_status = WL_DISCONNECTED;
static std::string g_cur_ssid;
static std::vector<brucemod_native_radio::MockWifiAp> g_last_scan;
} // namespace

extern "C" {
esp_err_t esp_wifi_init(const wifi_init_config_t *c) { (void)c; return ESP_OK; }
esp_err_t esp_wifi_deinit(void) { return ESP_OK; }
esp_err_t esp_wifi_set_mode(wifi_mode_t mode) { g_wifi_mode = mode; return ESP_OK; }
esp_err_t esp_wifi_get_mode(wifi_mode_t *mode) { if (mode) *mode = g_wifi_mode; return ESP_OK; }
esp_err_t esp_wifi_start(void) { return ESP_OK; }
esp_err_t esp_wifi_stop(void) { return ESP_OK; }
esp_err_t esp_wifi_restore(void) { return ESP_OK; }
esp_err_t esp_wifi_connect(void) { return ESP_OK; }
esp_err_t esp_wifi_disconnect(void) { g_wl_status = WL_DISCONNECTED; return ESP_OK; }
esp_err_t esp_wifi_set_config(wifi_interface_t i, wifi_config_t *c) { (void)i; (void)c; return ESP_OK; }
esp_err_t esp_wifi_get_config(wifi_interface_t i, wifi_config_t *c) {
    (void)i;
    if (c) memset(c, 0, sizeof(*c));
    return ESP_OK;
}
esp_err_t esp_wifi_set_mac(wifi_interface_t ifx, const uint8_t mac[6]) {
    if (!mac) return ESP_ERR_INVALID_ARG;
    memcpy(ifx == WIFI_IF_AP ? g_ap_mac : g_sta_mac, mac, 6);
    return ESP_OK;
}
esp_err_t esp_wifi_get_mac(wifi_interface_t ifx, uint8_t mac[6]) {
    if (!mac) return ESP_ERR_INVALID_ARG;
    memcpy(mac, ifx == WIFI_IF_AP ? g_ap_mac : g_sta_mac, 6);
    return ESP_OK;
}
esp_err_t esp_wifi_set_promiscuous(bool en) {
    {
        std::lock_guard<std::mutex> lk(brucemod_native_radio::g_radio_mtx);
        brucemod_native_radio::g_promisc_en = en;
    }
    brucemod_native_radio::pump_promiscuous_frames();
    return ESP_OK;
}
esp_err_t esp_wifi_get_promiscuous(bool *en) {
    if (en) *en = brucemod_native_radio::g_promisc_en;
    return ESP_OK;
}
esp_err_t esp_wifi_set_promiscuous_rx_cb(wifi_promiscuous_cb_t cb) {
    std::lock_guard<std::mutex> lk(brucemod_native_radio::g_radio_mtx);
    brucemod_native_radio::g_promisc_cb = cb;
    return ESP_OK;
}
esp_err_t esp_wifi_set_promiscuous_filter(const wifi_promiscuous_filter_t *f) { (void)f; return ESP_OK; }
esp_err_t esp_wifi_set_promiscuous_ctrl_filter(const wifi_promiscuous_filter_t *f) { (void)f; return ESP_OK; }
esp_err_t esp_wifi_set_channel(uint8_t primary, wifi_second_chan_t second) {
    (void)second;
    g_wifi_chan = primary;
    brucemod_native_radio::drain_shm_radio_packets();
    return ESP_OK;
}
esp_err_t esp_wifi_get_channel(uint8_t *primary, wifi_second_chan_t *second) {
    if (primary) *primary = g_wifi_chan;
    if (second) *second = WIFI_SECOND_CHAN_NONE;
    return ESP_OK;
}
esp_err_t esp_wifi_set_country(const wifi_country_t *c) { if (c) g_wifi_country = *c; return ESP_OK; }
esp_err_t esp_wifi_get_country(wifi_country_t *c) { if (c) *c = g_wifi_country; return ESP_OK; }
esp_err_t esp_wifi_set_max_tx_power(int8_t power) { g_wifi_tx_pwr = power; return ESP_OK; }
esp_err_t esp_wifi_get_max_tx_power(int8_t *power) { if (power) *power = g_wifi_tx_pwr; return ESP_OK; }
esp_err_t esp_wifi_80211_tx(wifi_interface_t ifx, const void *buffer, int len, bool en_sys_seq) {
    (void)ifx; (void)en_sys_seq;
    if (buffer && len > 0) {
        brucemod_native_radio::emit_radio_tx_event(0x20, static_cast<const uint8_t *>(buffer), (uint16_t)std::min(len, 512));
    }
    return ESP_OK;
}
esp_err_t esp_wifi_ap_get_sta_list(wifi_sta_list_t *sta) {
    if (sta) memset(sta, 0, sizeof(*sta));
    return ESP_OK;
}
esp_err_t esp_wifi_ap_deauth_sta(uint16_t aid) { (void)aid; return ESP_OK; }
esp_err_t esp_wifi_set_ps(int type) { (void)type; return ESP_OK; }
} // extern "C"

WiFiClass WiFi;

wl_status_t WiFiClass::begin(const char *ssid, const char *passphrase, int32_t channel, const uint8_t *bssid, bool connect) {
    (void)passphrase; (void)channel; (void)bssid;
    g_cur_ssid = ssid ? ssid : "";
    g_wifi_mode = WIFI_MODE_STA;
    g_wl_status = connect ? WL_CONNECTED : WL_DISCONNECTED;
    return g_wl_status;
}
wl_status_t WiFiClass::begin() { return g_wl_status; }
bool WiFiClass::disconnect(bool wifioff, bool eraseap) {
    (void)eraseap;
    g_wl_status = WL_DISCONNECTED;
    if (wifioff) g_wifi_mode = WIFI_MODE_NULL;
    return true;
}
bool WiFiClass::mode(wifi_mode_t m) { g_wifi_mode = m; return true; }
wifi_mode_t WiFiClass::getMode() { return g_wifi_mode; }
wl_status_t WiFiClass::status() { return g_wl_status; }
bool WiFiClass::softAP(const char *ssid, const char *passphrase, int channel, int ssid_hidden, int max_connection, bool ftm_responder) {
    (void)passphrase; (void)ssid_hidden; (void)max_connection; (void)ftm_responder;
    g_cur_ssid = ssid ? ssid : "BruceMod";
    g_wifi_chan = (uint8_t)channel;
    g_wifi_mode = WIFI_MODE_AP;
    return true;
}
bool WiFiClass::softAPdisconnect(bool wifioff) {
    if (wifioff) g_wifi_mode = WIFI_MODE_NULL;
    return true;
}
uint8_t *WiFiClass::softAPmacAddress(uint8_t *mac) {
    if (mac) memcpy(mac, g_ap_mac, 6);
    return mac;
}
uint8_t *WiFiClass::macAddress(uint8_t *mac) {
    if (mac) memcpy(mac, g_sta_mac, 6);
    return mac;
}
String WiFiClass::macAddress() {
    char buf[20];
    snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X", g_sta_mac[0], g_sta_mac[1], g_sta_mac[2], g_sta_mac[3], g_sta_mac[4], g_sta_mac[5]);
    return String(buf);
}
String WiFiClass::SSID() const { return String(g_cur_ssid.c_str()); }
int32_t WiFiClass::channel() const { return g_wifi_chan; }

int16_t WiFiClass::scanNetworks(bool async, bool show_hidden, bool passive, uint32_t max_ms_per_chan, uint8_t channel) {
    (void)async; (void)show_hidden; (void)passive; (void)max_ms_per_chan; (void)channel;
    brucemod_native_radio::drain_shm_radio_packets();
    std::lock_guard<std::mutex> lk(brucemod_native_radio::g_radio_mtx);
    g_last_scan = brucemod_native_radio::g_wifi_aps;
    return (int16_t)g_last_scan.size();
}
int16_t WiFiClass::scanComplete() { return (int16_t)g_last_scan.size(); }
void WiFiClass::scanDelete() { g_last_scan.clear(); }
String WiFiClass::SSID(uint8_t i) { return i < g_last_scan.size() ? String(g_last_scan[i].ssid) : String(""); }
wifi_auth_mode_t WiFiClass::encryptionType(uint8_t i) {
    return i < g_last_scan.size() ? (wifi_auth_mode_t)g_last_scan[i].authmode : WIFI_AUTH_OPEN;
}
int32_t WiFiClass::RSSI(uint8_t i) { return i < g_last_scan.size() ? g_last_scan[i].rssi : -100; }
uint8_t *WiFiClass::BSSID(uint8_t i, uint8_t *bssid) {
    static uint8_t s_zero[6] = {0};
    if (i >= g_last_scan.size()) return s_zero;
    if (bssid) {
        memcpy(bssid, g_last_scan[i].bssid, 6);
        return bssid;
    }
    return g_last_scan[i].bssid;
}
String WiFiClass::BSSIDstr(uint8_t i) {
    if (i >= g_last_scan.size()) return String("00:00:00:00:00:00");
    const uint8_t *b = g_last_scan[i].bssid;
    char buf[20];
    snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X", b[0], b[1], b[2], b[3], b[4], b[5]);
    return String(buf);
}
int32_t WiFiClass::channel(uint8_t i) { return i < g_last_scan.size() ? g_last_scan[i].channel : 1; }

/* ---------------- NimBLE & L2CAP COC ---------------- */

NimBLEUUID::NimBLEUUID(uint16_t u16) {
    char buf[8];
    snprintf(buf, sizeof(buf), "0x%04x", u16);
    _u = buf;
}
NimBLEUUID::NimBLEUUID(uint32_t u32) {
    char buf[12];
    snprintf(buf, sizeof(buf), "0x%08x", u32);
    _u = buf;
}

NimBLEAddress::NimBLEAddress(const uint8_t addr[6], uint8_t type) : _type(type) {
    if (addr) {
        for (int i = 0; i < 6; ++i) _val[5 - i] = addr[i];
    }
}
NimBLEAddress::NimBLEAddress(const std::string &strAddr, uint8_t type) : _type(type) {
    unsigned int b[6] = {0};
    if (sscanf(strAddr.c_str(), "%x:%x:%x:%x:%x:%x", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) == 6) {
        for (int i = 0; i < 6; ++i) _val[5 - i] = (uint8_t)b[i];
    }
}
std::string NimBLEAddress::toString() const {
    char buf[20];
    snprintf(buf, sizeof(buf), "%02x:%02x:%02x:%02x:%02x:%02x", _val[5], _val[4], _val[3], _val[2], _val[1], _val[0]);
    return std::string(buf);
}

void NimBLEAdvertisementData::setFlags(uint8_t flags) {
    uint8_t d[3] = {2, 0x01, flags};
    addData(d, 3);
}
void NimBLEAdvertisementData::setName(const std::string &name, bool isComplete) {
    uint8_t len = (uint8_t)std::min<size_t>(29, name.size());
    _payload.push_back((uint8_t)(len + 1));
    _payload.push_back(isComplete ? 0x09 : 0x08);
    _payload.insert(_payload.end(), name.begin(), name.begin() + len);
}
void NimBLEAdvertisementData::setManufacturerData(const std::string &data) {
    setManufacturerData(reinterpret_cast<const uint8_t *>(data.data()), data.size());
}
void NimBLEAdvertisementData::setManufacturerData(const uint8_t *data, size_t len) {
    if (!data || len == 0) return;
    uint8_t clen = (uint8_t)std::min<size_t>(29, len);
    _payload.push_back((uint8_t)(clen + 1));
    _payload.push_back(0xFF);
    _payload.insert(_payload.end(), data, data + clen);
}
void NimBLEAdvertisementData::setServiceData(const NimBLEUUID &uuid, const std::string &data) {
    setServiceData(uuid, reinterpret_cast<const uint8_t *>(data.data()), data.size());
}
void NimBLEAdvertisementData::setServiceData(const NimBLEUUID &uuid, const uint8_t *data, size_t len) {
    (void)uuid;
    if (data && len > 0) addData(data, len);
}
void NimBLEAdvertisementData::setCompleteServices(const NimBLEUUID &uuid) { (void)uuid; }
void NimBLEAdvertisementData::setAppearance(uint16_t appearance) {
    uint8_t d[4] = {3, 0x19, (uint8_t)(appearance & 0xFF), (uint8_t)(appearance >> 8)};
    addData(d, 4);
}
void NimBLEAdvertisementData::addData(const uint8_t *data, size_t length) {
    if (data && length > 0) _payload.insert(_payload.end(), data, data + length);
}

bool NimBLEAdvertisedDevice::isAdvertisingService(const NimBLEUUID &uuid) const {
    for (const auto &u : _services) {
        if (u == uuid) return true;
    }
    return false;
}
std::string NimBLEAdvertisedDevice::toString() const {
    return "Name: " + _name + ", Address: " + _addr.toString();
}

namespace {
static bool g_ble_inited = false;
static NimBLEScan g_ble_scan;
static NimBLEAdvertising g_ble_adv;
static NimBLEServer *g_ble_server = nullptr;

NimBLEAdvertisedDevice convert_mock_adv(const brucemod_native_radio::MockBleAdv &m) {
    NimBLEAdvertisedDevice d;
    d._addr = NimBLEAddress(m.mac, BLE_ADDR_PUBLIC);
    d._rssi = m.rssi;
    d._name.assign(reinterpret_cast<const char *>(m.name.data()), m.name.size());
    d._mfg.assign(reinterpret_cast<const char *>(m.mfg.data()), m.mfg.size());
    if (!m.raw_ad.empty()) {
        d._payload = m.raw_ad;
    } else {
        NimBLEAdvertisementData builder;
        if (!d._name.empty()) builder.setName(d._name);
        if (!m.mfg.empty()) builder.setManufacturerData(m.mfg.data(), m.mfg.size());
        d._payload = builder.getPayload();
    }
    return d;
}
} // namespace

void NimBLEScan::pollAsync() {
    NimBLEScanCallbacks *cbs = nullptr;
    uint8_t maxRes = 255;
    {
        std::lock_guard<std::mutex> lk(_scan_mtx);
        if (!_scanning) return;
        cbs = _cbs;
        maxRes = _max_results;
    }
    brucemod_native_radio::drain_shm_radio_packets();
    std::vector<brucemod_native_radio::MockBleAdv> batch;
    {
        std::lock_guard<std::mutex> lk(brucemod_native_radio::g_radio_mtx);
        if (brucemod_native_radio::g_ble_advs.empty()) return;
        batch = std::move(brucemod_native_radio::g_ble_advs);
        brucemod_native_radio::g_ble_advs.clear();
    }
    for (const auto &m : batch) {
        NimBLEAdvertisedDevice dev = convert_mock_adv(m);
        {
            std::lock_guard<std::mutex> lk(_scan_mtx);
            if (maxRes > 0 && _results.size() < maxRes) {
                _results.push_back(dev);
            }
            cbs = _cbs;
        }
        if (cbs) {
            cbs->onDiscovered(&dev);
            cbs->onResult(&dev);
            if (auto *legacy = dynamic_cast<NimBLEAdvertisedDeviceCallbacks *>(cbs)) {
                legacy->onResult(&dev);
            }
        }
    }
}

extern "C" void native_hal_poll_ble_scan(void) {
    g_ble_scan.pollAsync();
}

bool NimBLEScan::start(uint32_t duration, bool isContinue, bool restart) {
    (void)restart;
    {
        std::lock_guard<std::mutex> lk(_scan_mtx);
        if (!isContinue) _results.clear();
        _scanning = true;
    }
    pollAsync();
    if (duration > 0 && duration <= 30) {
        /* Cap blocking scan duration in fast native tests to 60ms while pumping newly injected packets */
        for (int i = 0; i < 3; ++i) {
            delay(20);
            pollAsync();
        }
        NimBLEScanCallbacks *cbs = nullptr;
        NimBLEScanResults snap;
        {
            std::lock_guard<std::mutex> lk(_scan_mtx);
            _scanning = false;
            cbs = _cbs;
            snap = NimBLEScanResults(_results);
        }
        if (cbs) cbs->onScanEnd(snap, 0);
    }
    return true;
}

NimBLEScanResults NimBLEScan::getResults(uint32_t duration, bool is_continue) {
    start(duration, is_continue, true);
    std::lock_guard<std::mutex> lk(_scan_mtx);
    _scanning = false;
    return NimBLEScanResults(_results);
}

bool NimBLEScan::stop() {
    std::lock_guard<std::mutex> lk(_scan_mtx);
    _scanning = false;
    return true;
}

bool NimBLEAdvertising::start(uint32_t duration, const NimBLEAddress *dirAddr) {
    (void)duration;
    _advertising = true;
    const uint8_t *addr_bytes = dirAddr ? dirAddr->getVal() : nullptr;
    brucemod_native_radio::emit_radio_tx_event(0x02, addr_bytes, addr_bytes ? 6 : 0);
    return true;
}
bool NimBLEAdvertising::stop() { _advertising = false; return true; }
void NimBLEAdvertising::setAdvertisementData(NimBLEAdvertisementData &advData) {
    auto p = advData.getPayload();
    brucemod_native_radio::emit_radio_tx_event(0x03, p.data(), (uint16_t)std::min<size_t>(p.size(), 64));
}

NimBLEAdvertising *NimBLEServer::getAdvertising() { return &g_ble_adv; }

bool NimBLEClient::connect(const NimBLEAddress &address, bool deleteAttributes, bool asyncConnect, bool exchangeMTU) {
    (void)deleteAttributes; (void)asyncConnect; (void)exchangeMTU;
    brucemod_native_radio::drain_shm_radio_packets();
    int rc = 0;
    {
        std::lock_guard<std::mutex> lk(brucemod_native_radio::g_radio_mtx);
        rc = brucemod_native_radio::g_ble_connect_rc;
    }
    brucemod_native_radio::emit_radio_tx_event(0x01, address.getVal(), 6);
    _connected = (rc == 0);
    if (_connected && _svcs.empty()) {
        auto *gap = new NimBLERemoteService(NimBLEUUID((uint16_t)0x1800));
        gap->addMockCharacteristic(NimBLEUUID((uint16_t)0x2A00), NIMBLE_PROPERTY::READ, "CardputerPeer");
        _svcs.push_back(gap);

        auto *batt = new NimBLERemoteService(NimBLEUUID((uint16_t)0x180F));
        batt->addMockCharacteristic(
            NimBLEUUID((uint16_t)0x2A19),
            NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY,
            std::string("\x55", 1)
        );
        _svcs.push_back(batt);
    }
    return _connected;
}

bool NimBLEClient::disconnect() {
    _connected = false;
    return true;
}

bool NimBLEDevice::init(const std::string &deviceName) {
    (void)deviceName;
    g_ble_inited = true;
    return true;
}
void NimBLEDevice::deinit(bool clearAll) {
    (void)clearAll;
    g_ble_inited = false;
    g_ble_scan.clearResults();
}
bool NimBLEDevice::isInitialized() { return g_ble_inited; }
void NimBLEDevice::setPower(int dbm) { (void)dbm; }
NimBLEScan *NimBLEDevice::getScan() { return &g_ble_scan; }
NimBLEAdvertising *NimBLEDevice::getAdvertising() { return &g_ble_adv; }
NimBLEServer *NimBLEDevice::createServer() {
    if (!g_ble_server) g_ble_server = new NimBLEServer();
    return g_ble_server;
}
NimBLEClient *NimBLEDevice::createClient() { return new NimBLEClient(); }
bool NimBLEDevice::deleteClient(NimBLEClient *pClient) {
    delete pClient;
    return true;
}

extern "C" {

struct os_mbuf *os_msys_get_pkthdr(uint16_t dsize, uint16_t user_hdr_len) {
    (void)user_hdr_len;
    uint16_t cap = dsize > 0 ? dsize : 128;
    auto *m = new os_mbuf();
    m->om_data = new uint8_t[cap]();
    m->om_len = 0;
    m->om_cap = cap;
    return m;
}

int os_mbuf_append(struct os_mbuf *om, const void *data, uint16_t len) {
    if (!om || !data) return -1;
    if (om->om_len + len > om->om_cap) {
        uint16_t new_cap = (uint16_t)(om->om_len + len + 64);
        auto *nb = new uint8_t[new_cap]();
        if (om->om_len > 0) memcpy(nb, om->om_data, om->om_len);
        delete[] om->om_data;
        om->om_data = nb;
        om->om_cap = new_cap;
    }
    memcpy(om->om_data + om->om_len, data, len);
    om->om_len = (uint16_t)(om->om_len + len);
    return 0;
}

int os_mbuf_free_chain(struct os_mbuf *om) {
    if (om) {
        delete[] om->om_data;
        delete om;
    }
    return 0;
}

static ble_l2cap_chan g_mock_l2cap_chan{1, 0x0080, 100};
static ble_l2cap_event_fn *g_mock_l2cap_cb = nullptr;
static void *g_mock_l2cap_arg = nullptr;

int ble_l2cap_connect(
    uint16_t conn_handle,
    uint16_t psm,
    uint16_t mtu,
    struct os_mbuf *sdu_rx,
    ble_l2cap_event_fn *cb,
    void *cb_arg
) {
    if (sdu_rx) os_mbuf_free_chain(sdu_rx);
    g_mock_l2cap_chan.conn_handle = conn_handle;
    g_mock_l2cap_chan.psm = psm;
    g_mock_l2cap_chan.mtu = mtu;
    g_mock_l2cap_cb = cb;
    g_mock_l2cap_arg = cb_arg;
    if (cb) {
        ble_l2cap_event ev{};
        ev.type = BLE_L2CAP_EVENT_COC_CONNECTED;
        ev.connect.status = 0;
        ev.connect.conn_handle = conn_handle;
        ev.connect.chan = &g_mock_l2cap_chan;
        cb(&ev, cb_arg);
    }
    return 0;
}

int ble_l2cap_send(struct ble_l2cap_chan *chan, struct os_mbuf *sdu_tx) {
    if (!chan || !sdu_tx) return BLE_HS_EINVAL;
    brucemod_native_radio::drain_shm_radio_packets();
    int rc = 0;
    {
        std::lock_guard<std::mutex> lk(brucemod_native_radio::g_radio_mtx);
        if (brucemod_native_radio::g_ble_estalled_remaining > 0) {
            brucemod_native_radio::g_ble_estalled_remaining--;
            rc = BLE_HS_ESTALLED;
        }
    }
    brucemod_native_radio::emit_radio_tx_event(0x10, sdu_tx->om_data, std::min<uint16_t>(sdu_tx->om_len, 80));
    /* In NimBLE, both 0 and BLE_HS_ESTALLED transfer ownership of sdu_tx to the host stack! */
    os_mbuf_free_chain(sdu_tx);
    if (rc == BLE_HS_ESTALLED && g_mock_l2cap_cb) {
        ble_l2cap_event ev{};
        ev.type = BLE_L2CAP_EVENT_COC_TX_UNSTALLED;
        ev.tx_unstalled.conn_handle = chan->conn_handle;
        ev.tx_unstalled.chan = chan;
        ev.tx_unstalled.status = 0;
        g_mock_l2cap_cb(&ev, g_mock_l2cap_arg);
    }
    return rc;
}

int ble_l2cap_disconnect(struct ble_l2cap_chan *chan) {
    if (chan && g_mock_l2cap_cb) {
        ble_l2cap_event ev{};
        ev.type = BLE_L2CAP_EVENT_COC_DISCONNECTED;
        ev.disconnect.conn_handle = chan->conn_handle;
        ev.disconnect.chan = chan;
        g_mock_l2cap_cb(&ev, g_mock_l2cap_arg);
    }
    return 0;
}

} // extern "C"

/* ---------------- Loopback POSIX WiFiClient & HTTPClient ---------------- */

#include "HTTPClient.h"
#include <arpa/inet.h>
#include <cerrno>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

NativeTcpSocketState::~NativeTcpSocketState() {
    if (fd >= 0) {
        ::close(fd);
        fd = -1;
    }
    open = false;
}

WiFiClient::WiFiClient() : _sock(std::make_shared<NativeTcpSocketState>()) {}

int WiFiClient::connect(IPAddress ip, uint16_t port) {
    return connect(ip.toString().c_str(), port, 3000);
}

int WiFiClient::connect(const char *host, uint16_t port) {
    return connect(host, port, 3000);
}

int WiFiClient::connect(IPAddress ip, uint16_t port, int32_t timeout_ms) {
    return connect(ip.toString().c_str(), port, timeout_ms);
}

int WiFiClient::connect(const char *host, uint16_t port, int32_t timeout_ms) {
    (void)timeout_ms;
    stop();
    if (!host || port == 0) return 0;
    // Sandbox guard: only permit loopback connections in native tests
    if (strcmp(host, "127.0.0.1") != 0 && strcmp(host, "localhost") != 0) {
        return 0;
    }

    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return 0;

#ifdef SO_NOSIGPIPE
    int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
    struct timeval tv{};
    tv.tv_sec = 3;
    tv.tv_usec = 0;
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (::connect(fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) != 0) {
        ::close(fd);
        return 0;
    }

    _sock = std::make_shared<NativeTcpSocketState>();
    _sock->fd = fd;
    _sock->open = true;
    return 1;
}

size_t WiFiClient::write(uint8_t b) {
    return write(&b, 1);
}

size_t WiFiClient::write(const uint8_t *buf, size_t size) {
    if (!_sock || !_sock->open || _sock->fd < 0 || !buf || size == 0) return 0;
    size_t total = 0;
    while (total < size) {
        ssize_t n = ::send(_sock->fd, buf + total, size - total, 0);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            _sock->open = false;
            break;
        }
        total += (size_t)n;
    }
    return total;
}

void WiFiClient::injectRxBytes(const uint8_t *data, size_t len) {
    if (!_sock || !data || len == 0) return;
    _sock->rxBuf.insert(_sock->rxBuf.end(), data, data + len);
}

int WiFiClient::available() {
    if (!_sock) return 0;
    if (_sock->rxPos < _sock->rxBuf.size()) {
        return (int)(_sock->rxBuf.size() - _sock->rxPos);
    }
    _sock->rxBuf.clear();
    _sock->rxPos = 0;
    if (!_sock->open || _sock->fd < 0) return 0;

    uint8_t tmp[4096];
    ssize_t n = ::recv(_sock->fd, tmp, sizeof(tmp), MSG_DONTWAIT);
    if (n > 0) {
        _sock->rxBuf.assign(tmp, tmp + n);
        return (int)n;
    }
    if (n == 0) {
        ::close(_sock->fd);
        _sock->fd = -1;
        _sock->open = false;
        return 0;
    }
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
        return 0;
    }
    ::close(_sock->fd);
    _sock->fd = -1;
    _sock->open = false;
    return 0;
}

int WiFiClient::read() {
    uint8_t b = 0;
    return read(&b, 1) == 1 ? (int)b : -1;
}

int WiFiClient::read(uint8_t *buf, size_t size) {
    if (!buf || size == 0 || !_sock) return 0;
    if (_sock->rxPos >= _sock->rxBuf.size()) {
        _sock->rxBuf.clear();
        _sock->rxPos = 0;
        if (_sock->open && _sock->fd >= 0) {
            struct pollfd pfd{};
            pfd.fd = _sock->fd;
            pfd.events = POLLIN;
            int prc = ::poll(&pfd, 1, 2000);
            if (prc > 0) {
                uint8_t tmp[4096];
                ssize_t n = ::recv(_sock->fd, tmp, sizeof(tmp), 0);
                if (n > 0) {
                    _sock->rxBuf.assign(tmp, tmp + n);
                } else if (n == 0 || (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK)) {
                    ::close(_sock->fd);
                    _sock->fd = -1;
                    _sock->open = false;
                }
            } else if (prc == 0) {
                return 0;
            }
        }
    }
    size_t avail = _sock->rxBuf.size() - _sock->rxPos;
    if (avail == 0) return 0;
    size_t toCopy = std::min(size, avail);
    memcpy(buf, _sock->rxBuf.data() + _sock->rxPos, toCopy);
    _sock->rxPos += toCopy;
    if (_sock->rxPos >= _sock->rxBuf.size()) {
        _sock->rxBuf.clear();
        _sock->rxPos = 0;
    }
    return (int)toCopy;
}

int WiFiClient::peek() {
    if (!_sock) return -1;
    if (_sock->rxPos >= _sock->rxBuf.size()) {
        _sock->rxBuf.clear();
        _sock->rxPos = 0;
        if (_sock->open && _sock->fd >= 0) {
            struct pollfd pfd{};
            pfd.fd = _sock->fd;
            pfd.events = POLLIN;
            if (::poll(&pfd, 1, 2000) > 0) {
                uint8_t tmp[4096];
                ssize_t n = ::recv(_sock->fd, tmp, sizeof(tmp), 0);
                if (n > 0) {
                    _sock->rxBuf.assign(tmp, tmp + n);
                } else if (n == 0 || (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK)) {
                    ::close(_sock->fd);
                    _sock->fd = -1;
                    _sock->open = false;
                }
            }
        }
    }
    if (_sock->rxPos < _sock->rxBuf.size()) {
        return (int)_sock->rxBuf[_sock->rxPos];
    }
    return -1;
}

void WiFiClient::stop() {
    if (!_sock) return;
    if (_sock->fd >= 0) {
        ::close(_sock->fd);
        _sock->fd = -1;
    }
    _sock->open = false;
    _sock->rxBuf.clear();
    _sock->rxPos = 0;
}

uint8_t WiFiClient::connected() {
    if (!_sock) return 0;
    if (_sock->rxPos < _sock->rxBuf.size()) return 1;
    if (_sock->open && _sock->fd >= 0) {
        // Trigger non-blocking check so immediate EOF updates _sock->open
        available();
        return (_sock->open || _sock->rxPos < _sock->rxBuf.size()) ? 1 : 0;
    }
    return 0;
}

bool HTTPClient::begin(const String &url) {
    end();
    _url = url;
    return _url.length() > 0;
}

bool HTTPClient::begin(WiFiClient &c, const String &url) {
    (void)c;
    return begin(url);
}

void HTTPClient::end() {
    _ownedClient.stop();
    _size = -1;
    _reqHeaders.clear();
    _respHeaders.clear();
}

bool HTTPClient::connected() {
    return _ownedClient.connected() != 0;
}

void HTTPClient::addHeader(const String &n, const String &v, bool first, bool replace) {
    (void)first;
    if (replace) {
        for (auto &kv : _reqHeaders) {
            if (kv.first.equalsIgnoreCase(n)) {
                kv.second = v;
                return;
            }
        }
    }
    _reqHeaders.push_back({n, v});
}

String HTTPClient::header(const char *name) {
    if (!name) return "";
    for (const auto &kv : _respHeaders) {
        if (kv.first.equalsIgnoreCase(name)) return kv.second;
    }
    return "";
}

bool HTTPClient::hasHeader(const char *name) {
    if (!name) return false;
    for (const auto &kv : _respHeaders) {
        if (kv.first.equalsIgnoreCase(name)) return true;
    }
    return false;
}

int HTTPClient::sendRequest(const char *type, const String &payload) {
    return sendRequest(
        type,
        payload.length() > 0 ? reinterpret_cast<uint8_t *>(const_cast<char *>(payload.c_str())) : nullptr,
        payload.length()
    );
}

int HTTPClient::sendRequest(const char *type, uint8_t *payload, size_t size) {
    _ownedClient.stop();
    _respHeaders.clear();
    _size = -1;

    String u = _url;
    int schemeEnd = u.indexOf("://");
    if (schemeEnd < 0) return -1;
    String scheme = u.substring(0, schemeEnd);
    scheme.toLowerCase();
    if (scheme != "http" && scheme != "https") return -1;

    String rest = u.substring(schemeEnd + 3);
    int pathStart = rest.indexOf('/');
    String hostPort = (pathStart >= 0) ? rest.substring(0, pathStart) : rest;
    String path = (pathStart >= 0) ? rest.substring(pathStart) : "/";

    String host = hostPort;
    uint16_t port = (scheme == "https") ? 443 : 80;
    int colon = hostPort.indexOf(':');
    if (colon >= 0) {
        host = hostPort.substring(0, colon);
        port = (uint16_t)hostPort.substring(colon + 1).toInt();
    }

    if (!_ownedClient.connect(host.c_str(), port, _connectTimeoutMs)) {
        return -1;
    }

    String req = String(type ? type : "GET") + " " + path + " HTTP/1.1\r\n";
    req += "Host: " + hostPort + "\r\n";
    req += "Connection: close\r\n";
    bool hasUa = false;
    for (const auto &kv : _reqHeaders) {
        if (kv.first.equalsIgnoreCase("User-Agent")) hasUa = true;
        req += kv.first + ": " + kv.second + "\r\n";
    }
    if (!hasUa) req += "User-Agent: BruceMod-Cardputer\r\n";
    if (payload && size > 0) {
        req += "Content-Length: " + String((unsigned long)size) + "\r\n";
    }
    req += "\r\n";

    if (_ownedClient.write(reinterpret_cast<const uint8_t *>(req.c_str()), req.length()) != req.length()) {
        _ownedClient.stop();
        return -1;
    }
    if (payload && size > 0) {
        if (_ownedClient.write(payload, size) != size) {
            _ownedClient.stop();
            return -1;
        }
    }

    // Read status line + headers up to "\r\n\r\n" (cap 8 KB)
    std::string hdrRaw;
    hdrRaw.reserve(512);
    uint8_t b = 0;
    while (hdrRaw.size() < 8192) {
        int r = _ownedClient.read(&b, 1);
        if (r <= 0) break;
        hdrRaw.push_back((char)b);
        size_t n = hdrRaw.size();
        if (n >= 4 && hdrRaw[n - 4] == '\r' && hdrRaw[n - 3] == '\n' &&
            hdrRaw[n - 2] == '\r' && hdrRaw[n - 1] == '\n') {
            break;
        }
    }

    size_t eoh = hdrRaw.find("\r\n\r\n");
    if (eoh == std::string::npos) {
        _ownedClient.stop();
        return -1;
    }

    size_t firstCrlf = hdrRaw.find("\r\n");
    std::string statusLine = hdrRaw.substr(0, firstCrlf);
    int statusCode = -1;
    size_t sp = statusLine.find(' ');
    if (sp != std::string::npos) {
        statusCode = atoi(statusLine.c_str() + sp + 1);
    }
    if (statusCode <= 0) {
        _ownedClient.stop();
        return -1;
    }

    size_t pos = firstCrlf + 2;
    while (pos < eoh) {
        size_t next = hdrRaw.find("\r\n", pos);
        if (next == std::string::npos || next > eoh) next = eoh;
        std::string line = hdrRaw.substr(pos, next - pos);
        size_t cpos = line.find(':');
        if (cpos != std::string::npos) {
            String k(line.substr(0, cpos).c_str());
            k.trim();
            String v(line.substr(cpos + 1).c_str());
            v.trim();
            _respHeaders.push_back({k, v});
            if (k.equalsIgnoreCase("Content-Length")) {
                _size = v.toInt();
            }
        }
        pos = next + 2;
    }

    return statusCode;
}

String HTTPClient::getString() {
    String out;
    if (_size > 0) out.reserve((unsigned int)_size);
    uint8_t buf[1024];
    while (_ownedClient.connected()) {
        int n = _ownedClient.read(buf, sizeof(buf));
        if (n <= 0) break;
        for (int i = 0; i < n; i++) out += (char)buf[i];
        if (_size > 0 && (int)out.length() >= _size) break;
    }
    end();
    return out;
}
