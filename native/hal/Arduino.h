#ifndef BRUCEMOD_ARDUINO_H
#define BRUCEMOD_ARDUINO_H

#include "freertos_shim.h"
#include "heap_tracker.h"
#include <cassert>
#include <cctype>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <functional>
#include <string>
#include <sys/types.h>
#include <vector>

typedef bool boolean;
typedef uint8_t byte;
typedef uint16_t word;

#ifndef IRAM_ATTR
#define IRAM_ATTR
#endif
#ifndef DRAM_ATTR
#define DRAM_ATTR
#endif
#ifndef PROGMEM
#define PROGMEM
#endif
#ifndef PGM_P
#define PGM_P const char *
#endif
#define pgm_read_byte(addr)  (*(const uint8_t *)(addr))
#define pgm_read_word(addr)  (*(const uint16_t *)(addr))
#define pgm_read_dword(addr) (*(const uint32_t *)(addr))
#define pgm_read_ptr(addr)   (*(const void *const *)(addr))
#define F(str_literal)       (str_literal)
#define PSTR(str_literal)    (str_literal)
#define strncpy_P            strncpy
#define strcpy_P             strcpy
#define strcmp_P             strcmp
#define strlen_P             strlen
#define memcpy_P             memcpy
#define sprintf_P            sprintf
#define snprintf_P           snprintf
#ifndef _BV
#define _BV(b)               (1UL << (b))
#endif

#define LOW  0x0
#define HIGH 0x1

#define INPUT              0x01
#define OUTPUT             0x03
#define PULLUP             0x04
#define INPUT_PULLUP       0x05
#define PULLDOWN           0x08
#define INPUT_PULLDOWN     0x09
#define OPEN_DRAIN         0x10
#define OUTPUT_OPEN_DRAIN  0x13

#define RISING  0x01
#define FALLING 0x02
#define CHANGE  0x03
#define ONLOW   0x04
#define ONHIGH  0x05

#define DEC 10
#define HEX 16
#define OCT 8
#define BIN 2

#define PI         3.1415926535897932384626433832795
#define HALF_PI    1.5707963267948966192313216916398
#define TWO_PI     6.283185307179586476925286766559
#define DEG_TO_RAD 0.017453292519943295769236907684886
#define RAD_TO_DEG 57.295779513082320876798154814105

#define bit(b)                         (1UL << (b))
#define bitRead(value, bit)            (((value) >> (bit)) & 0x01)
#define bitSet(value, bit)             ((value) |= (1UL << (bit)))
#define bitClear(value, bit)           ((value) &= ~(1UL << (bit)))
#define bitWrite(value, bit, bitvalue) ((bitvalue) ? bitSet(value, bit) : bitClear(value, bit))
#define lowByte(w)                     ((uint8_t)((w) & 0xff))
#define highByte(w)                    ((uint8_t)((w) >> 8))
#define constrain(amt, low, high)      ((amt) < (low) ? (low) : ((amt) > (high) ? (high) : (amt)))
#define sq(x)                          ((x) * (x))
#define radians(deg)                   ((deg) * DEG_TO_RAD)
#define degrees(rad)                   ((rad) * RAD_TO_DEG)

template <typename T, typename U>
constexpr auto min(T a, U b) -> typename std::common_type<T, U>::type {
    using C = typename std::common_type<T, U>::type;
    return (static_cast<C>(a) < static_cast<C>(b)) ? static_cast<C>(a) : static_cast<C>(b);
}
template <typename T, typename U>
constexpr auto max(T a, U b) -> typename std::common_type<T, U>::type {
    using C = typename std::common_type<T, U>::type;
    return (static_cast<C>(a) > static_cast<C>(b)) ? static_cast<C>(a) : static_cast<C>(b);
}
static inline bool isAscii(int c) { return (c & ~0x7F) == 0; }
static inline bool isDigit(int c) { return std::isdigit((unsigned char)c) != 0; }
static inline bool isPrintable(int c) { return std::isprint((unsigned char)c) != 0; }
static inline void noInterrupts() {}
static inline void interrupts() {}

typedef int gpio_num_t;
#define GPIO_NUM_NC  (-1)
#define GPIO_NUM_0   0
#define GPIO_NUM_32  32
#define GPIO_NUM_33  33
#define GPIO_NUM_MAX 49
#define GPIO_PIN_COUNT 49
#define CONFIG_SOC_GPIO_OUT_RANGE_MAX 48
#define CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ 240
#define SERIAL_8N1 0x800001c

#ifndef SHIFT
#define SHIFT 0x80
#endif
#ifndef KEY_LEFT_CTRL
#define KEY_LEFT_CTRL 0x80
#define KEY_LEFT_SHIFT 0x81
#define KEY_LEFT_ALT 0x82
#define KEY_FN 0xff
#define KEY_OPT 0x83
#define KEY_BACKSPACE 0x2a
#define KEY_TAB 0x2b
#define KEY_ENTER 0x28
#endif

#define digitalPinToInterrupt(p) (p)

#define log_d(fmt, ...) do { } while (0)
#define log_v(fmt, ...) do { } while (0)
#define log_i(fmt, ...) do { } while (0)
#define log_w(fmt, ...) do { } while (0)
#define log_e(fmt, ...) do { } while (0)

class __FlashStringHelper;

class String {
private:
    std::string _s;

public:
    String() = default;
    String(const char *cstr) : _s(cstr ? cstr : "") {}
    String(const char *cstr, unsigned int len) : _s(cstr ? cstr : "", cstr ? len : 0) {}
    String(const std::string &s) : _s(s) {}
    String(const String &) = default;
    String(String &&) noexcept = default;
    String &operator=(const String &) = default;
    String &operator=(String &&) noexcept = default;
    String &operator=(const char *cstr) {
        _s = cstr ? cstr : "";
        return *this;
    }

    String(char c) : _s(1, c) {}
    String(unsigned char val, unsigned char base = 10);
    String(int val, unsigned char base = 10);
    String(unsigned int val, unsigned char base = 10);
    String(long val, unsigned char base = 10);
    String(unsigned long val, unsigned char base = 10);
    String(long long val, unsigned char base = 10);
    String(unsigned long long val, unsigned char base = 10);
    String(float val, unsigned int decimalPlaces = 2);
    String(double val, unsigned int decimalPlaces = 2);

    typedef void (String::*StringIfHelperType)() const;
    void StringIfHelper() const {}

    unsigned int length() const { return (unsigned int)_s.size(); }
    bool isEmpty() const { return _s.empty(); }
    operator StringIfHelperType() const { return _s.empty() ? nullptr : &String::StringIfHelper; }
    void clear() { _s.clear(); }
    bool reserve(unsigned int size) {
        _s.reserve(size);
        return true;
    }

    const char *c_str() const { return _s.c_str(); }
    const std::string &std_str() const { return _s; }
    char charAt(unsigned int idx) const { return idx < _s.size() ? _s[idx] : '\0'; }
    void setCharAt(unsigned int idx, char c) {
        if (idx < _s.size()) _s[idx] = c;
    }
    char operator[](unsigned int idx) const { return idx < _s.size() ? _s[idx] : '\0'; }
    char &operator[](unsigned int idx) { return _s[idx]; }

    void getBytes(unsigned char *buf, unsigned int bufsize, unsigned int index = 0) const;
    void toCharArray(char *buf, unsigned int bufsize, unsigned int index = 0) const;

    bool concat(const String &s) {
        _s += s._s;
        return true;
    }
    bool concat(const char *cstr) {
        if (cstr) _s += cstr;
        return true;
    }
    bool concat(const char *cstr, unsigned int len) {
        if (cstr && len > 0) _s.append(cstr, len);
        return true;
    }
    bool concat(char c) {
        _s.push_back(c);
        return true;
    }
    bool concat(int num) {
        _s += String(num)._s;
        return true;
    }
    bool concat(unsigned int num) {
        _s += String(num)._s;
        return true;
    }
    bool concat(long num) {
        _s += String(num)._s;
        return true;
    }
    bool concat(unsigned long num) {
        _s += String(num)._s;
        return true;
    }
    bool concat(float num) {
        _s += String(num)._s;
        return true;
    }
    bool concat(double num) {
        _s += String(num)._s;
        return true;
    }

    String &operator+=(const String &rhs) {
        _s += rhs._s;
        return *this;
    }
    String &operator+=(const char *cstr) {
        if (cstr) _s += cstr;
        return *this;
    }
    String &operator+=(char c) {
        _s.push_back(c);
        return *this;
    }
    String &operator+=(int num) { return (*this += String(num)); }
    String &operator+=(unsigned int num) { return (*this += String(num)); }
    String &operator+=(long num) { return (*this += String(num)); }
    String &operator+=(unsigned long num) { return (*this += String(num)); }

    friend String operator+(const String &lhs, const String &rhs) { return String(lhs._s + rhs._s); }
    friend String operator+(const String &lhs, const char *rhs) { return String(lhs._s + (rhs ? rhs : "")); }
    friend String operator+(const char *lhs, const String &rhs) { return String(std::string(lhs ? lhs : "") + rhs._s); }
    friend String operator+(const String &lhs, char rhs) { return String(lhs._s + std::string(1, rhs)); }
    friend String operator+(char lhs, const String &rhs) { return String(std::string(1, lhs) + rhs._s); }

    int compareTo(const String &s) const { return _s.compare(s._s); }
    bool equals(const String &s) const { return _s == s._s; }
    bool equals(const char *cstr) const { return _s == (cstr ? cstr : ""); }
    bool equalsIgnoreCase(const String &s) const;

    bool operator==(const String &rhs) const { return _s == rhs._s; }
    bool operator==(const char *cstr) const { return _s == (cstr ? cstr : ""); }
    friend bool operator==(const char *lhs, const String &rhs) { return (lhs ? lhs : "") == rhs._s; }
    bool operator!=(const String &rhs) const { return !(*this == rhs); }
    bool operator!=(const char *cstr) const { return !(*this == cstr); }
    friend bool operator!=(const char *lhs, const String &rhs) { return !(lhs == rhs); }
    bool operator<(const String &rhs) const { return _s < rhs._s; }
    bool operator>(const String &rhs) const { return _s > rhs._s; }
    bool operator<=(const String &rhs) const { return _s <= rhs._s; }
    bool operator>=(const String &rhs) const { return _s >= rhs._s; }

    bool startsWith(const String &prefix, unsigned int offset = 0) const;
    bool endsWith(const String &suffix) const;
    int indexOf(char ch, unsigned int fromIndex = 0) const;
    int indexOf(const String &str, unsigned int fromIndex = 0) const;
    int lastIndexOf(char ch) const;
    int lastIndexOf(char ch, unsigned int fromIndex) const;
    int lastIndexOf(const String &str) const;
    int lastIndexOf(const String &str, unsigned int fromIndex) const;

    String substring(unsigned int beginIndex) const;
    String substring(unsigned int beginIndex, unsigned int endIndex) const;

    void replace(char find, char repl);
    void replace(const String &find, const String &repl);
    void remove(unsigned int index);
    void remove(unsigned int index, unsigned int count);
    void toLowerCase();
    void toUpperCase();
    void trim();

    long toInt() const;
    float toFloat() const;
    double toDouble() const;

    const char *begin() const { return _s.data(); }
    const char *end() const { return _s.data() + _s.size(); }
    char *begin() { return _s.data(); }
    char *end() { return _s.data() + _s.size(); }
};

class Print;

class Printable {
public:
    virtual ~Printable() = default;
    virtual size_t printTo(Print &p) const = 0;
};

class Print {
public:
    virtual ~Print() = default;
    virtual size_t write(uint8_t b) = 0;
    virtual size_t write(const uint8_t *buffer, size_t size);
    size_t write(const char *str) {
        if (!str) return 0;
        return write(reinterpret_cast<const uint8_t *>(str), strlen(str));
    }
    size_t write(const char *buffer, size_t size) {
        return write(reinterpret_cast<const uint8_t *>(buffer), size);
    }

    size_t print(const String &s);
    size_t print(const char *str);
    size_t print(char c);
    size_t print(unsigned char b, int base = DEC);
    size_t print(int n, int base = DEC);
    size_t print(unsigned int n, int base = DEC);
    size_t print(long n, int base = DEC);
    size_t print(unsigned long n, int base = DEC);
    size_t print(long long n, int base = DEC);
    size_t print(unsigned long long n, int base = DEC);
    size_t print(double n, int digits = 2);
    size_t print(const Printable &x);

    size_t println(void);
    size_t println(const String &s);
    size_t println(const char *str);
    size_t println(char c);
    size_t println(unsigned char b, int base = DEC);
    size_t println(int n, int base = DEC);
    size_t println(unsigned int n, int base = DEC);
    size_t println(long n, int base = DEC);
    size_t println(unsigned long n, int base = DEC);
    size_t println(long long n, int base = DEC);
    size_t println(unsigned long long n, int base = DEC);
    size_t println(double n, int digits = 2);
    size_t println(const Printable &x);

    size_t printf(const char *format, ...) __attribute__((format(printf, 2, 3)));
    size_t vprintf(const char *format, va_list arg);
    virtual void flush() {}
};

class Stream : public Print {
protected:
    unsigned long _timeout = 1000;

public:
    virtual int available() = 0;
    virtual int read() = 0;
    virtual int peek() = 0;

    void setTimeout(unsigned long timeout) { _timeout = timeout; }
    unsigned long getTimeout() const { return _timeout; }

    size_t readBytes(char *buffer, size_t length);
    size_t readBytes(uint8_t *buffer, size_t length) {
        return readBytes(reinterpret_cast<char *>(buffer), length);
    }
    size_t readBytesUntil(char terminator, char *buffer, size_t length);
    size_t readBytesUntil(char terminator, uint8_t *buffer, size_t length) {
        return readBytesUntil(terminator, reinterpret_cast<char *>(buffer), length);
    }
    String readString();
    String readStringUntil(char terminator);
    long parseInt();
    float parseFloat();
};

class IPAddress : public Printable {
private:
    uint8_t _bytes[4]{0, 0, 0, 0};

public:
    IPAddress() = default;
    IPAddress(uint8_t b0, uint8_t b1, uint8_t b2, uint8_t b3) : _bytes{b0, b1, b2, b3} {}
    explicit IPAddress(uint32_t addr) {
        _bytes[0] = (uint8_t)(addr & 0xFF);
        _bytes[1] = (uint8_t)((addr >> 8) & 0xFF);
        _bytes[2] = (uint8_t)((addr >> 16) & 0xFF);
        _bytes[3] = (uint8_t)((addr >> 24) & 0xFF);
    }
    bool fromString(const char *address);
    bool fromString(const String &address) { return fromString(address.c_str()); }
    operator uint32_t() const {
        return ((uint32_t)_bytes[0]) | ((uint32_t)_bytes[1] << 8) | ((uint32_t)_bytes[2] << 16) |
               ((uint32_t)_bytes[3] << 24);
    }
    bool operator==(const IPAddress &rhs) const { return memcmp(_bytes, rhs._bytes, 4) == 0; }
    bool operator!=(const IPAddress &rhs) const { return !(*this == rhs); }
    uint8_t operator[](int idx) const { return _bytes[idx & 3]; }
    uint8_t &operator[](int idx) { return _bytes[idx & 3]; }
    String toString() const;
    size_t printTo(Print &p) const override { return p.print(toString()); }
};

const IPAddress INADDR_NONE(0, 0, 0, 0);

class HardwareSerial : public Stream {
private:
    int _uart_num = 0;

public:
    explicit HardwareSerial(int uart_num = 0) : _uart_num(uart_num) {}
    void begin(unsigned long baud = 115200, uint32_t config = 0, int8_t rxPin = -1, int8_t txPin = -1, bool invert = false);
    bool end() { return true; }
    size_t setRxBufferSize(size_t sz) { return sz; }
    size_t setTxBufferSize(size_t sz) { return sz; }
    int available() override;
    int read() override;
    int peek() override;
    size_t write(uint8_t b) override;
    size_t write(const uint8_t *buffer, size_t size) override;
    void flush() override {}
    operator bool() const { return true; }
};

extern HardwareSerial Serial;
extern HardwareSerial Serial0;
extern HardwareSerial Serial1;
extern HardwareSerial Serial2;

class ESPClass {
public:
    void restart() {}
    uint32_t getHeapSize() { return native_heap_get_total(); }
    uint32_t getFreeHeap() { return native_heap_get_free(); }
    uint32_t getMinFreeHeap() { return native_heap_get_min_free(); }
    uint32_t getMaxAllocHeap() { return native_heap_get_free(); }
    uint32_t getPsramSize() { return 0; }
    uint32_t getFreePsram() { return 0; }
    uint32_t getMinFreePsram() { return 0; }
    uint32_t getMaxAllocPsram() { return 0; }
    uint32_t getFlashChipSize() { return 8 * 1024 * 1024; }
    uint32_t getFlashChipSpeed() { return 80000000; }
    uint32_t getCpuFreqMHz() { return 240; }
    const char *getSdkVersion() { return "v5.5-brucemod-native"; }
    const char *getChipModel() { return "ESP32-S3"; }
    uint8_t getChipRevision() { return 2; }
    uint8_t getChipCores() { return 2; }
    uint64_t getEfuseMac() { return 0x332211CCBBAAULL; }
    uint32_t getSketchSize() { return 3800000; }
    uint32_t getFreeSketchSpace() { return 5111808 - 3800000; }
};

extern ESPClass ESP;

unsigned long millis(void);
unsigned long micros(void);
void delay(uint32_t ms);
void delayMicroseconds(uint32_t us);
void yield(void);

void pinMode(uint8_t pin, uint8_t mode);
void digitalWrite(uint8_t pin, uint8_t val);
int digitalRead(uint8_t pin);
uint16_t analogRead(uint8_t pin);
uint32_t analogReadMilliVolts(uint8_t pin);
void analogReadResolution(uint8_t bits);
void analogSetAttenuation(uint8_t attenuation);
void analogWrite(uint8_t pin, int value);

void attachInterrupt(uint8_t pin, void (*isr)(void), int mode);
void attachInterruptArg(uint8_t pin, void (*isr)(void *), void *arg, int mode);
void detachInterrupt(uint8_t pin);

double ledcSetup(uint8_t chan, double freq, uint8_t bit_num);
void ledcAttachPin(uint8_t pin, uint8_t chan);
bool ledcAttach(uint8_t pin, uint32_t freq, uint8_t resolution);
bool ledcDetach(uint8_t pin);
void ledcDetachPin(uint8_t pin);
void ledcWrite(uint8_t chan_or_pin, uint32_t duty);
uint32_t ledcWriteTone(uint8_t chan, uint32_t freq);
void tone(uint8_t pin, unsigned int frequency, unsigned long duration = 0);
void noTone(uint8_t pin);

long random(long howbig);
long random(long howsmall, long howbig);
void randomSeed(unsigned long seed);
long map(long x, long in_min, long in_max, long out_min, long out_max);

static inline uint32_t getCpuFrequencyMhz() { return 240; }
static inline bool setCpuFrequencyMhz(uint32_t mhz) { (void)mhz; return true; }
static inline void enableLoopWDT() {}
static inline void disableLoopWDT() {}
static inline void feedLoopWDT() {}
static inline void enableCore0WDT() {}
static inline void disableCore0WDT() {}
static inline void esp_deep_sleep_start() {}
static inline void configTime(long gmtOffset_sec, int daylightOffset_sec, const char *server1, const char *server2 = nullptr, const char *server3 = nullptr) {
    (void)gmtOffset_sec; (void)daylightOffset_sec; (void)server1; (void)server2; (void)server3;
}
static inline BaseType_t xTaskCreateUniversal(
    TaskFunction_t pxTaskCode, const char *pcName, uint32_t usStackDepth, void *pvParameters,
    UBaseType_t uxPriority, TaskHandle_t *pxCreatedTask, BaseType_t xCoreID
) {
    return xTaskCreatePinnedToCore(pxTaskCode, pcName, usStackDepth, pvParameters, uxPriority, pxCreatedTask, xCoreID);
}
#ifndef taskYIELD
#define taskYIELD() yield()
#endif

extern const String emptyString;

#include "driver/gpio.h"
#include "esp_idf_shims.h"
#if defined(ARDUINO_M5STACK_CARDPUTER) && __has_include(<pins_arduino.h>)
#include <pins_arduino.h>
#endif

#endif /* BRUCEMOD_ARDUINO_H */
