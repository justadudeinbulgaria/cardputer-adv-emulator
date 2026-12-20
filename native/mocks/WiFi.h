#ifndef BRUCEMOD_WIFI_H
#define BRUCEMOD_WIFI_H

#include "Arduino.h"
#include "esp_wifi.h"
#include "WiFiClient.h"
#include "WiFiUdp.h"

typedef enum {
    WL_NO_SHIELD = 255,
    WL_IDLE_STATUS = 0,
    WL_NO_SSID_AVAIL = 1,
    WL_SCAN_COMPLETED = 2,
    WL_CONNECTED = 3,
    WL_CONNECT_FAILED = 4,
    WL_CONNECTION_LOST = 5,
    WL_DISCONNECTED = 6
} wl_status_t;

#define WIFI_OFF    WIFI_MODE_NULL
#define WIFI_STA    WIFI_MODE_STA
#define WIFI_AP     WIFI_MODE_AP
#define WIFI_AP_STA WIFI_MODE_APSTA

#define WIFI_SCAN_RUNNING (-1)
#define WIFI_SCAN_FAILED  (-2)

typedef int wifi_event_id_t;
typedef int WiFiEvent_t;
struct WiFiEventInfo_t {
    struct { uint8_t mac[6]; uint8_t aid; } wifi_ap_staconnected;
    struct { uint8_t mac[6]; uint8_t aid; uint8_t reason; } wifi_ap_stadisconnected;
    struct { uint8_t reason; } wifi_sta_disconnected;
};
#define ARDUINO_EVENT_WIFI_READY 0
#define ARDUINO_EVENT_WIFI_STA_CONNECTED 4
#define ARDUINO_EVENT_WIFI_STA_DISCONNECTED 5
#define ARDUINO_EVENT_WIFI_STA_GOT_IP 7
#define ARDUINO_EVENT_WIFI_AP_STACONNECTED 14
#define ARDUINO_EVENT_WIFI_AP_STADISCONNECTED 15

class WiFiClass {
public:
    wl_status_t begin(const char *ssid, const char *passphrase = nullptr, int32_t channel = 0, const uint8_t *bssid = nullptr, bool connect = true);
    wl_status_t begin(const String &ssid, const String &passphrase = String()) { return begin(ssid.c_str(), passphrase.c_str()); }
    wl_status_t begin();
    bool config(IPAddress local_ip, IPAddress gateway, IPAddress subnet, IPAddress dns1 = IPAddress(), IPAddress dns2 = IPAddress()) {
        (void)local_ip; (void)gateway; (void)subnet; (void)dns1; (void)dns2;
        return true;
    }
    bool disconnect(bool wifioff = false, bool eraseap = false);
    bool eraseAP() { return true; }

    bool mode(wifi_mode_t m);
    wifi_mode_t getMode();
    wl_status_t status();
    bool isConnected() { return status() == WL_CONNECTED; }

    bool softAP(const char *ssid, const char *passphrase = nullptr, int channel = 1, int ssid_hidden = 0, int max_connection = 4, bool ftm_responder = false);
    bool softAP(const String &ssid, const String &passphrase = String(), int channel = 1, int ssid_hidden = 0, int max_connection = 4, bool ftm_responder = false) {
        return softAP(ssid.c_str(), passphrase.c_str(), channel, ssid_hidden, max_connection, ftm_responder);
    }
    bool softAPConfig(IPAddress local_ip, IPAddress gateway, IPAddress subnet) {
        (void)local_ip; (void)gateway; (void)subnet;
        return true;
    }
    bool softAPdisconnect(bool wifioff = false);
    uint8_t softAPgetStationNum() { return 0; }
    IPAddress softAPIP() { return IPAddress(192, 168, 4, 1); }
    String softAPSSID() const { return SSID(); }
    String softAPmacAddress() { return String("AA:BB:CC:11:22:34"); }
    uint8_t *softAPmacAddress(uint8_t *mac);

    IPAddress localIP() { return IPAddress(192, 168, 1, 100); }
    IPAddress subnetMask() { return IPAddress(255, 255, 255, 0); }
    IPAddress gatewayIP() { return IPAddress(192, 168, 1, 1); }
    IPAddress dnsIP(uint8_t dns_no = 0) { (void)dns_no; return IPAddress(8, 8, 8, 8); }
    IPAddress broadcastIP() { return IPAddress(192, 168, 1, 255); }
    IPAddress networkID() { return IPAddress(192, 168, 1, 0); }
    uint8_t subnetCIDR() { return 24; }

    String macAddress();
    uint8_t *macAddress(uint8_t *mac);
    String SSID() const;
    String psk() const { return String(""); }
    String BSSIDstr() const { return String("11:22:33:44:55:66"); }
    int8_t RSSI() const { return -48; }
    int32_t channel() const;

    bool setHostname(const char *hostname) { (void)hostname; return true; }
    const char *getHostname() { return "brucemod"; }
    bool setSleep(bool enabled) { (void)enabled; return true; }
    bool setTxPower(int power) { (void)power; return true; }
    bool setAutoReconnect(bool autoReconnect) { (void)autoReconnect; return true; }

    int16_t scanNetworks(bool async = false, bool show_hidden = false, bool passive = false, uint32_t max_ms_per_chan = 300, uint8_t channel = 0);
    int16_t scanComplete();
    void scanDelete();
    String SSID(uint8_t i);
    wifi_auth_mode_t encryptionType(uint8_t i);
    int32_t RSSI(uint8_t i);
    uint8_t *BSSID(uint8_t i, uint8_t *bssid = nullptr);
    String BSSIDstr(uint8_t i);
    int32_t channel(uint8_t i);

    int hostByName(const char *aHostname, IPAddress &aResult) {
        return aResult.fromString(aHostname) ? 1 : 0;
    }

    template <typename T>
    wifi_event_id_t onEvent(T cb, int event = 0) { (void)cb; (void)event; return 1; }
    void removeEvent(wifi_event_id_t id) { (void)id; }
};

extern WiFiClass WiFi;

#endif /* BRUCEMOD_WIFI_H */
