#ifndef BRUCEMOD_NIMBLE_MOCK_H
#define BRUCEMOD_NIMBLE_MOCK_H

#include "Arduino.h"
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#define NIMBLE_V2_PLUS 1

#ifndef HID_KEYBOARD
#define HID_KEYBOARD 0x03C1
#define HID_MOUSE    0x03C2
#define HID_JOYSTICK 0x03C3
#define HID_GAMEPAD  0x03C4
#endif

#define BLE_ADDR_PUBLIC 0x00
#define BLE_ADDR_RANDOM 0x01
#define BLE_GAP_CONN_MODE_NON 0
#define BLE_GAP_CONN_MODE_DIR 1
#define BLE_GAP_CONN_MODE_UND 2

#define ESP_PWR_LVL_P9  9
#define ESP_PWR_LVL_P21 21

namespace NIMBLE_PROPERTY {
constexpr uint32_t READ = 0x0002;
constexpr uint32_t WRITE = 0x0008;
constexpr uint32_t WRITE_NR = 0x0004;
constexpr uint32_t NOTIFY = 0x0010;
constexpr uint32_t INDICATE = 0x0020;
constexpr uint32_t READ_ENC = 0x0200;
constexpr uint32_t WRITE_ENC = 0x0800;
} // namespace NIMBLE_PROPERTY

class NimBLEUUID {
private:
    std::string _u;

public:
    NimBLEUUID() = default;
    NimBLEUUID(const char *u) : _u(u ? u : "") {}
    NimBLEUUID(const std::string &u) : _u(u) {}
    explicit NimBLEUUID(uint16_t u16);
    explicit NimBLEUUID(uint32_t u32);
    std::string toString() const { return _u; }
    bool equals(const NimBLEUUID &other) const { return _u == other._u; }
    bool operator==(const NimBLEUUID &rhs) const { return _u == rhs._u; }
    bool operator!=(const NimBLEUUID &rhs) const { return _u != rhs._u; }
    uint8_t bitSize() const { return _u.size() <= 6 ? 16 : 128; }
};

class NimBLEAddress {
private:
    uint8_t _val[6]{0};
    uint8_t _type = BLE_ADDR_PUBLIC;

public:
    NimBLEAddress() = default;
    NimBLEAddress(const uint8_t addr[6], uint8_t type = BLE_ADDR_PUBLIC);
    explicit NimBLEAddress(const std::string &strAddr, uint8_t type = BLE_ADDR_PUBLIC);
    std::string toString() const;
    uint8_t getType() const { return _type; }
    const uint8_t *getVal() const { return _val; }
    const uint8_t *getBase() const { return _val; }
    bool operator==(const NimBLEAddress &rhs) const { return memcmp(_val, rhs._val, 6) == 0; }
};

class NimBLEAdvertisementData {
private:
    std::vector<uint8_t> _payload;

public:
    void setFlags(uint8_t flags);
    void setName(const std::string &name, bool isComplete = true);
    void setShortName(const std::string &name) { setName(name, false); }
    void setManufacturerData(const std::string &data);
    void setManufacturerData(const uint8_t *data, size_t len);
    void setManufacturerData(const std::vector<uint8_t> &data) { setManufacturerData(data.data(), data.size()); }
    void setServiceData(const NimBLEUUID &uuid, const std::string &data);
    void setServiceData(const NimBLEUUID &uuid, const uint8_t *data, size_t len);
    void setCompleteServices(const NimBLEUUID &uuid);
    void setPartialServices(const NimBLEUUID &uuid) { setCompleteServices(uuid); }
    void addServiceUUID(const NimBLEUUID &uuid) { setCompleteServices(uuid); }
    void addServiceUUID(const char *uuid) { setCompleteServices(NimBLEUUID(uuid)); }
    void setAppearance(uint16_t appearance);
    void addData(const uint8_t *data, size_t length);
    void addData(const std::string &data) { addData(reinterpret_cast<const uint8_t *>(data.data()), data.size()); }
    void addData(const std::vector<uint8_t> &data) { addData(data.data(), data.size()); }
    void clearData() { _payload.clear(); }
    std::vector<uint8_t> getPayload() const { return _payload; }
};

class NimBLEAdvertisedDevice {
public:
    NimBLEAddress _addr;
    int _rssi = -60;
    std::string _name;
    std::string _mfg;
    std::vector<uint8_t> _payload;
    std::vector<NimBLEUUID> _services;

    NimBLEAddress getAddress() const { return _addr; }
    int getRSSI() const { return _rssi; }
    bool haveName() const { return !_name.empty(); }
    std::string getName() const { return _name; }
    bool haveManufacturerData() const { return !_mfg.empty(); }
    std::string getManufacturerData() const { return _mfg; }
    template <typename T> T getManufacturerData() const { return T(); }
    bool haveServiceUUID() const { return !_services.empty(); }
    NimBLEUUID getServiceUUID(uint8_t idx = 0) const {
        return idx < _services.size() ? _services[idx] : NimBLEUUID();
    }
    bool isAdvertisingService(const NimBLEUUID &uuid) const;
    bool haveServiceData() const { return false; }
    std::string getServiceData(uint8_t idx = 0) const { (void)idx; return ""; }
    std::string getServiceData(const NimBLEUUID &uuid) const { (void)uuid; return ""; }
    bool haveAppearance() const { return false; }
    uint16_t getAppearance() const { return 0; }
    bool haveTXPower() const { return false; }
    int8_t getTXPower() const { return 0; }
    const std::vector<uint8_t> &getPayload() const { return _payload; }
    std::string toString() const;
};

class NimBLEScanCallbacks {
public:
    virtual ~NimBLEScanCallbacks() = default;
    virtual void onDiscovered(const NimBLEAdvertisedDevice *advertisedDevice) { (void)advertisedDevice; }
    virtual void onResult(const NimBLEAdvertisedDevice *advertisedDevice) { (void)advertisedDevice; }
    virtual void onScanEnd(const class NimBLEScanResults &results, int reason);
};

class NimBLEAdvertisedDeviceCallbacks : public NimBLEScanCallbacks {
public:
    virtual void onResult(NimBLEAdvertisedDevice *advertisedDevice) { (void)advertisedDevice; }
};

class NimBLEScanResults {
private:
    std::vector<NimBLEAdvertisedDevice> _devs;

public:
    NimBLEScanResults() = default;
    explicit NimBLEScanResults(std::vector<NimBLEAdvertisedDevice> devs) : _devs(std::move(devs)) {}
    int getCount() const { return (int)_devs.size(); }
    const NimBLEAdvertisedDevice *getDevice(uint32_t idx) const {
        return idx < _devs.size() ? &_devs[idx] : nullptr;
    }
    std::vector<const NimBLEAdvertisedDevice *>::const_iterator begin() const;
};

inline void NimBLEScanCallbacks::onScanEnd(const NimBLEScanResults &results, int reason) {
    (void)results;
    (void)reason;
}

class NimBLEScan {
private:
    mutable std::mutex _scan_mtx;
    NimBLEScanCallbacks *_cbs = nullptr;
    bool _scanning = false;
    uint8_t _max_results = 255;
    std::vector<NimBLEAdvertisedDevice> _results;

public:
    void setScanCallbacks(NimBLEScanCallbacks *cbs, bool wantDuplicates = false) {
        (void)wantDuplicates;
        std::lock_guard<std::mutex> lk(_scan_mtx);
        _cbs = cbs;
    }
    void setAdvertisedDeviceCallbacks(NimBLEScanCallbacks *cbs, bool wantDuplicates = false) {
        setScanCallbacks(cbs, wantDuplicates);
    }
    void setActiveScan(bool active) { (void)active; }
    void setInterval(uint16_t intervalMS) { (void)intervalMS; }
    void setWindow(uint16_t windowMS) { (void)windowMS; }
    void setMaxResults(uint8_t maxResults) {
        std::lock_guard<std::mutex> lk(_scan_mtx);
        _max_results = maxResults;
    }
    void setDuplicateFilter(bool enabled) { (void)enabled; }
    bool start(uint32_t duration, bool isContinue = false, bool restart = true);
    void pollAsync();
    NimBLEScanResults getResults(uint32_t duration, bool is_continue = false);
    NimBLEScanResults getResults() const {
        std::lock_guard<std::mutex> lk(_scan_mtx);
        return NimBLEScanResults(_results);
    }
    bool stop();
    bool isScanning() const {
        std::lock_guard<std::mutex> lk(_scan_mtx);
        return _scanning;
    }
    void clearResults() {
        std::lock_guard<std::mutex> lk(_scan_mtx);
        _results.clear();
    }
    void clearDuplicateCache() {}
};

class NimBLEAdvertising {
private:
    bool _advertising = false;

public:
    bool start(uint32_t duration = 0, const NimBLEAddress *dirAddr = nullptr);
    bool stop();
    bool isAdvertising() const { return _advertising; }
    void setAdvertisementData(NimBLEAdvertisementData &advData);
    void setScanResponseData(NimBLEAdvertisementData &scanData) { (void)scanData; }
    void clearData() {}
    void reset() { _advertising = false; }
    void setScanFilter(bool scanReqWhitelistOnly, bool connectWhitelistOnly) {
        (void)scanReqWhitelistOnly; (void)connectWhitelistOnly;
    }
    void enableScanResponse(bool enable) { (void)enable; }
    void setConnectableMode(uint8_t mode) { (void)mode; }
    void setDiscoverableMode(uint8_t mode) { (void)mode; }
    void setMinInterval(uint16_t mininterval) { (void)mininterval; }
    void setMaxInterval(uint16_t maxinterval) { (void)maxinterval; }
    void setAdvertisingInterval(uint16_t interval) { (void)interval; }
    void setAppearance(uint16_t appearance) { (void)appearance; }
    void addServiceUUID(const NimBLEUUID &uuid) { (void)uuid; }
    void addServiceUUID(const char *uuid) { (void)uuid; }
    void setName(const std::string &name) { (void)name; }
};

using NimBLEAttValue = std::string;

class NimBLEDescriptor {
private:
    std::string _val;

public:
    virtual ~NimBLEDescriptor() = default;
    void setValue(const uint8_t *data, size_t size) { _val.assign(reinterpret_cast<const char *>(data), size); }
    void setValue(const std::string &v) { _val = v; }
};

class NimBLE2904 : public NimBLEDescriptor {
public:
    void setFormat(uint8_t f) { (void)f; }
    void setUnit(uint16_t u) { (void)u; }
};

class NimBLECharacteristicCallbacks;
class NimBLECharacteristic {
private:
    NimBLEUUID _uuid;
    std::string _val;
    NimBLEDescriptor _desc;

public:
    explicit NimBLECharacteristic(const NimBLEUUID &u = NimBLEUUID()) : _uuid(u) {}
    NimBLEUUID getUUID() const { return _uuid; }
    void setCallbacks(NimBLECharacteristicCallbacks *cbs) { (void)cbs; }
    void addDescriptor(NimBLEDescriptor *desc) { delete desc; }
    void setValue(const uint8_t *data, size_t size) { _val.assign(reinterpret_cast<const char *>(data), size); }
    void setValue(const std::string &v) { _val = v; }
    void setValue(const String &v) { _val.assign(v.c_str(), v.length()); }
    template <typename T> void setValue(const T &v) { _val.assign(reinterpret_cast<const char *>(&v), sizeof(T)); }
    std::string getValue() const { return _val; }
    bool notify(bool is_notification = true) { (void)is_notification; return true; }
    bool notify(const uint8_t *data, size_t len, bool is_notification = true) {
        setValue(data, len);
        (void)is_notification;
        return true;
    }
    bool notify(const std::string &v, bool is_notification = true) {
        return notify(reinterpret_cast<const uint8_t *>(v.data()), v.size(), is_notification);
    }
    bool notify(const String &v, bool is_notification = true) {
        return notify(reinterpret_cast<const uint8_t *>(v.c_str()), v.length(), is_notification);
    }
    bool indicate() { return true; }
    NimBLEDescriptor *createDescriptor(const char *uuid, uint32_t properties = 0, uint16_t max_len = 100) {
        (void)uuid; (void)properties; (void)max_len;
        return &_desc;
    }
    NimBLEDescriptor *getDescriptorByUUID(const char *uuid) { (void)uuid; return &_desc; }
};

struct NimBLEConnInfo {
    uint16_t getConnHandle() const { return 1; }
    NimBLEAddress getAddress() const { return NimBLEAddress(); }
};

class NimBLECharacteristicCallbacks {
public:
    virtual ~NimBLECharacteristicCallbacks() = default;
    virtual void onRead(NimBLECharacteristic *pCharacteristic, NimBLEConnInfo &connInfo) {
        (void)pCharacteristic; (void)connInfo;
    }
    virtual void onWrite(NimBLECharacteristic *pCharacteristic, NimBLEConnInfo &connInfo) {
        (void)pCharacteristic; (void)connInfo;
    }
    virtual void onSubscribe(NimBLECharacteristic *pCharacteristic, NimBLEConnInfo &connInfo, uint16_t subValue) {
        (void)pCharacteristic; (void)connInfo; (void)subValue;
    }
    virtual void onRead(NimBLECharacteristic *pCharacteristic) { (void)pCharacteristic; }
    virtual void onWrite(NimBLECharacteristic *pCharacteristic) { (void)pCharacteristic; }
};

class NimBLEService {
private:
    NimBLEUUID _uuid;
    std::vector<NimBLECharacteristic *> _chars;

public:
    explicit NimBLEService(const NimBLEUUID &u) : _uuid(u) {}
    ~NimBLEService() {
        for (auto *c : _chars) delete c;
    }
    NimBLEUUID getUUID() const { return _uuid; }
    NimBLECharacteristic *createCharacteristic(uint16_t uuid16, uint32_t properties = 0, uint16_t max_len = 512) {
        return createCharacteristic(NimBLEUUID(uuid16), properties, max_len);
    }
    NimBLECharacteristic *createCharacteristic(const char *uuid, uint32_t properties = 0, uint16_t max_len = 512) {
        (void)properties; (void)max_len;
        auto *c = new NimBLECharacteristic(NimBLEUUID(uuid));
        _chars.push_back(c);
        return c;
    }
    NimBLECharacteristic *createCharacteristic(const NimBLEUUID &uuid, uint32_t properties = 0, uint16_t max_len = 512) {
        (void)properties; (void)max_len;
        auto *c = new NimBLECharacteristic(uuid);
        _chars.push_back(c);
        return c;
    }
    bool start() { return true; }
};

class NimBLEServerCallbacks {
public:
    virtual ~NimBLEServerCallbacks() = default;
    virtual void onConnect(class NimBLEServer *pServer, NimBLEConnInfo &connInfo) { (void)pServer; (void)connInfo; }
    virtual void onDisconnect(class NimBLEServer *pServer, NimBLEConnInfo &connInfo, int reason) {
        (void)pServer; (void)connInfo; (void)reason;
    }
    virtual void onConnect(class NimBLEServer *pServer) { (void)pServer; }
    virtual void onDisconnect(class NimBLEServer *pServer) { (void)pServer; }
    virtual void onMTUChange(uint16_t MTU, NimBLEConnInfo &connInfo) { (void)MTU; (void)connInfo; }
    virtual void onAuthenticationComplete(NimBLEConnInfo &connInfo) { (void)connInfo; }
};

class NimBLEServer {
private:
    std::vector<NimBLEService *> _svcs;

public:
    ~NimBLEServer() {
        for (auto *s : _svcs) delete s;
    }
    void setCallbacks(NimBLEServerCallbacks *cbs, bool deleteCallbacks = true) { (void)cbs; (void)deleteCallbacks; }
    NimBLEService *createService(const char *uuid) {
        auto *s = new NimBLEService(NimBLEUUID(uuid));
        _svcs.push_back(s);
        return s;
    }
    NimBLEService *createService(const NimBLEUUID &uuid) {
        auto *s = new NimBLEService(uuid);
        _svcs.push_back(s);
        return s;
    }
    uint16_t getConnectedCount() const { return 0; }
    NimBLEAdvertising *getAdvertising();
    void startAdvertising() {}
    void advertiseOnDisconnect(bool adv) { (void)adv; }
    void disconnect(uint16_t connId) { (void)connId; }
    void updateConnParams(uint16_t connHandle, uint16_t minInterval, uint16_t maxInterval, uint16_t latency, uint16_t timeout) {
        (void)connHandle; (void)minInterval; (void)maxInterval; (void)latency; (void)timeout;
    }
};

class NimBLERemoteCharacteristic {
private:
    NimBLEUUID _uuid;
    uint32_t _props = NIMBLE_PROPERTY::READ;
    std::string _val;

public:
    NimBLERemoteCharacteristic() = default;
    NimBLERemoteCharacteristic(const NimBLEUUID &u, uint32_t props, const std::string &val)
        : _uuid(u), _props(props), _val(val) {}
    NimBLEUUID getUUID() const { return _uuid; }
    bool canRead() const { return (_props & NIMBLE_PROPERTY::READ) != 0; }
    bool canWrite() const { return (_props & NIMBLE_PROPERTY::WRITE) != 0; }
    bool canWriteNoResponse() const { return (_props & NIMBLE_PROPERTY::WRITE_NR) != 0; }
    bool canNotify() const { return (_props & NIMBLE_PROPERTY::NOTIFY) != 0; }
    bool canIndicate() const { return (_props & NIMBLE_PROPERTY::INDICATE) != 0; }
    NimBLEAttValue readValue(time_t *timestamp = nullptr) {
        (void)timestamp;
        return _val;
    }
    bool writeValue(const uint8_t *data, size_t length, bool response = false) {
        (void)response;
        if (data && length > 0) _val.assign(reinterpret_cast<const char *>(data), length);
        return true;
    }
    bool writeValue(const std::string &v, bool response = false) {
        return writeValue(reinterpret_cast<const uint8_t *>(v.data()), v.size(), response);
    }
    bool subscribe(bool notifications = true, std::function<void(NimBLERemoteCharacteristic *, uint8_t *, size_t, bool)> cb = nullptr, bool response = false) {
        (void)notifications; (void)cb; (void)response;
        return true;
    }
};

class NimBLERemoteService {
private:
    NimBLEUUID _uuid;
    std::vector<NimBLERemoteCharacteristic *> _chars;

public:
    explicit NimBLERemoteService(const NimBLEUUID &u = NimBLEUUID()) : _uuid(u) {}
    ~NimBLERemoteService() {
        for (auto *c : _chars) delete c;
    }
    NimBLEUUID getUUID() const { return _uuid; }
    void addMockCharacteristic(const NimBLEUUID &u, uint32_t props, const std::string &val) {
        _chars.push_back(new NimBLERemoteCharacteristic(u, props, val));
    }
    NimBLERemoteCharacteristic *getCharacteristic(const char *uuid) const {
        return getCharacteristic(NimBLEUUID(uuid));
    }
    NimBLERemoteCharacteristic *getCharacteristic(const NimBLEUUID &uuid) const {
        for (auto *c : _chars) {
            if (c->getUUID() == uuid) return c;
        }
        return nullptr;
    }
    const std::vector<NimBLERemoteCharacteristic *> &getCharacteristics(bool refresh = false) const {
        (void)refresh;
        return _chars;
    }
};

class NimBLEClientCallbacks {
public:
    virtual ~NimBLEClientCallbacks() = default;
    virtual void onConnect(class NimBLEClient *pClient) { (void)pClient; }
    virtual void onDisconnect(class NimBLEClient *pClient, int reason = 0) { (void)pClient; (void)reason; }
};

class NimBLEClient {
private:
    bool _connected = false;
    uint16_t _conn_handle = 1;
    std::vector<NimBLERemoteService *> _svcs;

public:
    ~NimBLEClient() {
        for (auto *s : _svcs) delete s;
    }
    void setConnectTimeout(uint32_t timeout_ms) { (void)timeout_ms; }
    void setClientCallbacks(NimBLEClientCallbacks *cbs, bool deleteCallbacks = true) { (void)cbs; (void)deleteCallbacks; }
    void setConnectionParams(uint16_t minInterval, uint16_t maxInterval, uint16_t latency, uint16_t timeout, uint16_t scanInterval = 16, uint16_t scanWindow = 16) {
        (void)minInterval; (void)maxInterval; (void)latency; (void)timeout; (void)scanInterval; (void)scanWindow;
    }
    bool connect(const NimBLEAddress &address, bool deleteAttributes = true, bool asyncConnect = false, bool exchangeMTU = true);
    bool connect(const NimBLEAdvertisedDevice *device, bool deleteAttributes = true, bool asyncConnect = false, bool exchangeMTU = true) {
        return device ? connect(device->getAddress(), deleteAttributes, asyncConnect, exchangeMTU) : false;
    }
    bool disconnect();
    bool isConnected() const { return _connected; }
    uint16_t getConnHandle() const { return _conn_handle; }
    bool discoverAttributes() { return _connected; }
    NimBLERemoteService *getService(const char *uuid) { return getService(NimBLEUUID(uuid)); }
    NimBLERemoteService *getService(const NimBLEUUID &uuid) {
        for (auto *s : _svcs) {
            if (s->getUUID() == uuid) return s;
        }
        return nullptr;
    }
    const std::vector<NimBLERemoteService *> &getServices(bool refresh = false) {
        (void)refresh;
        static const std::vector<NimBLERemoteService *> kEmpty;
        return _connected ? _svcs : kEmpty;
    }
};

class NimBLEBeacon {
public:
    void setManufacturerId(uint16_t id) { (void)id; }
    void setProximityUUID(const NimBLEUUID &uuid) { (void)uuid; }
    void setMajor(uint16_t major) { (void)major; }
    void setMinor(uint16_t minor) { (void)minor; }
    void setSignalPower(int8_t pwr) { (void)pwr; }
    std::string getData() const { return std::string(25, '\x00'); }
};

class NimBLEHIDDevice {
private:
    NimBLECharacteristic _ch;
    NimBLEService _svc{NimBLEUUID((uint16_t)0x1812)};

public:
    explicit NimBLEHIDDevice(NimBLEServer *s) { (void)s; }
    NimBLECharacteristic *inputReport(uint8_t id) { (void)id; return &_ch; }
    NimBLECharacteristic *outputReport(uint8_t id) { (void)id; return &_ch; }
    NimBLECharacteristic *featureReport(uint8_t id) { (void)id; return &_ch; }
    void manufacturer(const std::string &m) { (void)m; }
    void pnp(uint8_t sig, uint16_t vid, uint16_t pid, uint16_t ver) { (void)sig; (void)vid; (void)pid; (void)ver; }
    void hidInfo(uint8_t country, uint8_t flags) { (void)country; (void)flags; }
    void reportMap(uint8_t *map, uint16_t size) { (void)map; (void)size; }
    void startServices() {}
    void setBatteryLevel(uint8_t level) { (void)level; }
    NimBLEService *hidService() { return &_svc; }
};

class NimBLEDevice {
public:
    static bool init(const std::string &deviceName);
    static void deinit(bool clearAll = false);
    static bool isInitialized();
    static void setPower(int dbm);
    static void setMTU(uint16_t mtu) { (void)mtu; }
    static void setOwnAddrType(uint8_t type, bool useNRPA = false) { (void)type; (void)useNRPA; }
    static bool setOwnAddr(const uint8_t *addr) { (void)addr; return true; }
    static bool setOwnAddr(const NimBLEAddress &addr) { (void)addr; return true; }
    static void setSecurityAuth(bool bonding, bool mitm, bool sc) { (void)bonding; (void)mitm; (void)sc; }
    static void setSecurityIOCap(uint8_t iocap) { (void)iocap; }
    static NimBLEScan *getScan();
    static NimBLEAdvertising *getAdvertising();
    static NimBLEServer *createServer();
    static NimBLEServer *getServer() { return createServer(); }
    static NimBLEClient *createClient();
    static bool deleteClient(NimBLEClient *pClient);
    static NimBLEAddress getAddress() { return NimBLEAddress("AA:BB:CC:11:22:35"); }
};

/* Classic BLE* aliases expected by NimBLE-Arduino compatibility mode */
using BLEDevice = NimBLEDevice;
using BLEScan = NimBLEScan;
using BLEScanResults = NimBLEScanResults;
using BLEAdvertisedDevice = NimBLEAdvertisedDevice;
using BLEAdvertisedDeviceCallbacks = NimBLEAdvertisedDeviceCallbacks;
using BLEScanCallbacks = NimBLEScanCallbacks;
using BLEAdvertising = NimBLEAdvertising;
using BLEAdvertisementData = NimBLEAdvertisementData;
using BLEAddress = NimBLEAddress;
using BLEUUID = NimBLEUUID;
using BLEServer = NimBLEServer;
using BLEServerCallbacks = NimBLEServerCallbacks;
using BLEService = NimBLEService;
using BLECharacteristic = NimBLECharacteristic;
using BLECharacteristicCallbacks = NimBLECharacteristicCallbacks;
using BLEDescriptor = NimBLEDescriptor;
using BLEClient = NimBLEClient;
using BLEClientCallbacks = NimBLEClientCallbacks;
using BLERemoteService = NimBLERemoteService;
using BLERemoteCharacteristic = NimBLERemoteCharacteristic;
using BLEBeacon = NimBLEBeacon;

#define BLE_SECURITY_ENC_ONLY 0
#define BLE_HS_IO_NO_INPUT_OUTPUT 3

#endif /* BRUCEMOD_NIMBLE_MOCK_H */
