#include "Arduino.h"
#include "driver/gpio.h"
#include "es8311_model.h"
#include "native_hal.h"
#include "tca8418_model.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <mutex>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <thread>
#include <unistd.h>

HardwareSerial Serial(0);
HardwareSerial Serial0(0);
HardwareSerial Serial1(1);
HardwareSerial Serial2(2);
ESPClass ESP;
const String emptyString("");

namespace {

auto g_start_time = std::chrono::steady_clock::now();

CardputerShm s_in_mem_shm{};
CardputerShm *g_shm = nullptr;
int g_shm_fd = -1;
std::string g_sd_dir;
std::string g_lfs_dir;
bool g_has_sd = false;
bool g_adv_profile = true;

Tca8418State g_tca;
Es8311State g_es8311;

struct GpioPinState {
    uint8_t mode = INPUT;
    int out_level = HIGH;
    int ext_in_level = HIGH;
    void (*isr_noarg)(void) = nullptr;
    void (*isr_arg)(void *) = nullptr;
    void *isr_ctx = nullptr;
    int isr_mode = 0;
};

constexpr int kMaxGpios = 64;
GpioPinState g_gpios[kMaxGpios];
bool g_std_matrix_pressed[4][14] = {{false}};
std::mutex g_serial_rx_mtx;
std::recursive_mutex g_i2c_mtx;
std::deque<uint8_t> g_serial0_rx;
std::deque<uint8_t> g_serial1_rx;

void decode_raw_key_to_matrix(uint8_t keyvalue, int &row, int &col) {
    uint8_t u = keyvalue % 10;
    uint8_t t = keyvalue / 10;
    if (u >= 1 && u <= 8 && t <= 6) {
        uint8_t u0 = u - 1;
        row = u0 & 0x03;
        col = (t << 1) | (u0 >> 2);
    } else {
        row = -1;
        col = -1;
    }
}

void update_std_matrix_inputs() {
    if (g_adv_profile) return;
    /* 74HC138 decoder on output_list = {8, 9, 11}, input_list = {13, 15, 3, 4, 5, 6, 7} */
    const int ins[7] = {13, 15, 3, 4, 5, 6, 7};
    int dec = (g_gpios[8].out_level ? 1 : 0) | (g_gpios[9].out_level ? 2 : 0) | (g_gpios[11].out_level ? 4 : 0);
    int raw_y = (dec > 3) ? (dec - 4) : dec;
    int target_row = 3 - raw_y;
    bool even_side = (dec > 3);

    for (int j = 0; j < 7; ++j) {
        int target_col = even_side ? (2 * j) : (2 * j + 1);
        bool pressed = (target_row >= 0 && target_row < 4 && target_col >= 0 && target_col < 14) &&
                       g_std_matrix_pressed[target_row][target_col];
        g_gpios[ins[j]].ext_in_level = pressed ? LOW : HIGH;
    }
}

void fire_gpio_isr_if_needed(int pin, int prev_level, int new_level) {
    if (pin < 0 || pin >= kMaxGpios || prev_level == new_level) return;
    GpioPinState &st = g_gpios[pin];
    if (!st.isr_noarg && !st.isr_arg) return;
    bool match = false;
    if (st.isr_mode == CHANGE) match = true;
    else if (st.isr_mode == FALLING && prev_level == HIGH && new_level == LOW) match = true;
    else if (st.isr_mode == RISING && prev_level == LOW && new_level == HIGH) match = true;
    if (match) {
        if (st.isr_arg) st.isr_arg(st.isr_ctx);
        else if (st.isr_noarg) st.isr_noarg();
    }
}

std::string int_to_base(unsigned long long val, bool neg, unsigned char base) {
    if (base < 2 || base > 36) base = 10;
    const char *digits = "0123456789abcdef";
    char buf[72];
    int pos = 70;
    buf[71] = '\0';
    if (val == 0) {
        buf[pos--] = '0';
    } else {
        while (val > 0 && pos >= 0) {
            buf[pos--] = digits[val % base];
            val /= base;
        }
    }
    if (neg && base == 10 && pos >= 0) {
        buf[pos--] = '-';
    }
    return std::string(&buf[pos + 1]);
}

} // namespace

/* ---------------- Native HAL Lifecycle ---------------- */

extern "C" bool native_hal_init(
    const char *shm_path,
    const char *sd_dir,
    const char *lfs_dir,
    bool adv_profile,
    size_t heap_limit_bytes
) {
    native_hal_shutdown();
    g_start_time = std::chrono::steady_clock::now();
    g_adv_profile = adv_profile;
    g_has_sd = (sd_dir != nullptr && sd_dir[0] != '\0');
    g_sd_dir = g_has_sd ? sd_dir : "";
    g_lfs_dir = lfs_dir ? lfs_dir : "/tmp/brucemod-lfs";

    for (int i = 0; i < kMaxGpios; ++i) {
        g_gpios[i] = GpioPinState{};
    }
    memset(g_std_matrix_pressed, 0, sizeof(g_std_matrix_pressed));
    tca8418_init(&g_tca);
    es8311_init(&g_es8311);

    if (shm_path && strcmp(shm_path, "__in_memory__") == 0) {
        g_shm = &s_in_mem_shm;
        memset(g_shm, 0, sizeof(CardputerShm));
        g_shm->magic = CARDPUTER_SHM_MAGIC;
        g_shm->version = CARDPUTER_SHM_VERSION;
        g_shm->width = CARDPUTER_FB_WIDTH;
        g_shm->height = CARDPUTER_FB_HEIGHT;
        g_shm->profile = adv_profile ? CARDPUTER_PROFILE_ADV : CARDPUTER_PROFILE_STD;
        g_shm->battery_mv = 4120;
        g_shm->backlight = 255;
    } else if (shm_path && shm_path[0] != '\0') {
        bool exists = (access(shm_path, F_OK) == 0);
        g_shm_fd = open(shm_path, O_RDWR | O_CREAT, 0600);
        if (g_shm_fd < 0) return false;
        struct stat st{};
        if (fstat(g_shm_fd, &st) != 0 || (size_t)st.st_size < sizeof(CardputerShm)) {
            if (ftruncate(g_shm_fd, sizeof(CardputerShm)) != 0) {
                close(g_shm_fd);
                g_shm_fd = -1;
                return false;
            }
            exists = false;
        }
        void *ptr = mmap(nullptr, sizeof(CardputerShm), PROT_READ | PROT_WRITE, MAP_SHARED, g_shm_fd, 0);
        if (ptr == MAP_FAILED) {
            close(g_shm_fd);
            g_shm_fd = -1;
            return false;
        }
        g_shm = static_cast<CardputerShm *>(ptr);
        if (!exists || g_shm->magic != CARDPUTER_SHM_MAGIC) {
            memset(g_shm, 0, sizeof(CardputerShm));
            g_shm->magic = CARDPUTER_SHM_MAGIC;
            g_shm->version = CARDPUTER_SHM_VERSION;
            g_shm->width = CARDPUTER_FB_WIDTH;
            g_shm->height = CARDPUTER_FB_HEIGHT;
            g_shm->profile = adv_profile ? CARDPUTER_PROFILE_ADV : CARDPUTER_PROFILE_STD;
            g_shm->battery_mv = 4120;
            g_shm->backlight = 255;
        }
    }

    native_heap_init(heap_limit_bytes);
    return true;
}

extern "C" void native_hal_shutdown(void) {
    native_freertos_shutdown_all_tasks();
    {
        std::lock_guard<std::mutex> lk(g_serial_rx_mtx);
        g_serial0_rx.clear();
        g_serial1_rx.clear();
    }
    if (g_shm) {
        if (g_shm != &s_in_mem_shm) {
            munmap(g_shm, sizeof(CardputerShm));
        }
        g_shm = nullptr;
    }
    if (g_shm_fd >= 0) {
        close(g_shm_fd);
        g_shm_fd = -1;
    }
}

extern "C" CardputerShm *native_hal_get_shm(void) {
    return g_shm;
}

extern "C" Tca8418State *native_hal_get_tca8418(void) {
    return &g_tca;
}

extern "C" Es8311State *native_hal_get_es8311(void) {
    return &g_es8311;
}

extern "C" bool native_hal_is_adv_profile(void) {
    return g_adv_profile;
}

extern "C" const char *native_hal_get_sd_dir(void) {
    return g_has_sd ? g_sd_dir.c_str() : nullptr;
}

extern "C" const char *native_hal_get_lfs_dir(void) {
    return g_lfs_dir.c_str();
}

extern "C" void native_hal_set_gpio_ext_input(int pin, int level) {
    if (pin < 0 || pin >= kMaxGpios) return;
    int norm = level ? HIGH : LOW;
    int prev = g_gpios[pin].ext_in_level;
    g_gpios[pin].ext_in_level = norm;
    fire_gpio_isr_if_needed(pin, prev, norm);
}

extern "C" void native_hal_sync_tca8418_irq(void) {
    if (!g_adv_profile) return;
    bool irq = tca8418_irq_active(&g_tca);
    if (g_shm) {
        if (irq) g_shm->flags |= CARDPUTER_FLAG_TCA8418_IRQ_LOW;
        else g_shm->flags &= ~CARDPUTER_FLAG_TCA8418_IRQ_LOW;
    }
    native_hal_set_gpio_ext_input(11, irq ? LOW : HIGH);
}

extern "C" void native_hal_sync_es8311_flags(void) {
    if (!g_shm) return;
    if (es8311_speaker_enabled(&g_es8311)) g_shm->flags |= CARDPUTER_FLAG_ES8311_SPKR_ON;
    else g_shm->flags &= ~CARDPUTER_FLAG_ES8311_SPKR_ON;

    if (es8311_mic_enabled(&g_es8311)) g_shm->flags |= CARDPUTER_FLAG_ES8311_MIC_ON;
    else g_shm->flags &= ~CARDPUTER_FLAG_ES8311_MIC_ON;
}

extern "C" void native_hal_i2c_lock(void) {
    g_i2c_mtx.lock();
}

extern "C" void native_hal_i2c_unlock(void) {
    g_i2c_mtx.unlock();
}

extern "C" void native_hal_flush_tft_text_if_idle(void);
extern "C" void __attribute__((weak)) native_hal_poll_ble_scan(void) {}

extern "C" void native_hal_poll_shm_inputs(void) {
    if (!g_shm) return;
    native_hal_flush_tft_text_if_idle();
    native_hal_poll_ble_scan();

    {
        std::lock_guard<std::recursive_mutex> i2c_lk(g_i2c_mtx);
        native_hal_set_gpio_ext_input(0, g_shm->gpio0_pressed ? LOW : HIGH);

        uint8_t ev = 0;
        while (cardputer_ring_read(&g_shm->key_ring.head, &g_shm->key_ring.tail, g_shm->key_ring.data, CARDPUTER_KEY_RING_SIZE, &ev, 1) == 1) {
            bool pressed = (ev & 0x80u) != 0u;
            uint8_t raw = ev & 0x7Fu;
            if (g_adv_profile) {
                tca8418_push_key(&g_tca, raw, pressed);
                native_hal_sync_tca8418_irq();
            } else {
                int r = -1, c = -1;
                decode_raw_key_to_matrix(raw, r, c);
                if (r >= 0 && r < 4 && c >= 0 && c < 14) {
                    g_std_matrix_pressed[r][c] = pressed;
                    update_std_matrix_inputs();
                }
            }
        }
    }

    uint8_t buf[256];
    uint32_t n = cardputer_ring_read(
        &g_shm->serial_rx_ring.head, &g_shm->serial_rx_ring.tail, g_shm->serial_rx_ring.data, CARDPUTER_SERIAL_RX_RING_SIZE, buf, sizeof(buf)
    );
    if (n > 0) {
        std::lock_guard<std::mutex> lk(g_serial_rx_mtx);
        for (uint32_t i = 0; i < n; ++i) g_serial0_rx.push_back(buf[i]);
    }

    uint32_t gn = cardputer_ring_read(
        &g_shm->gps_rx_ring.head, &g_shm->gps_rx_ring.tail, g_shm->gps_rx_ring.data, CARDPUTER_GPS_RX_RING_SIZE, buf, sizeof(buf)
    );
    if (gn > 0) {
        std::lock_guard<std::mutex> lk(g_serial_rx_mtx);
        for (uint32_t i = 0; i < gn; ++i) g_serial1_rx.push_back(buf[i]);
    }
}

extern "C" void native_hal_record_text(int x, int y, const char *text) {
    if (!g_shm || !text || !text[0]) return;
    std::string clean;
    for (const char *p = text; *p; ++p) {
        if (*p == '\n' || *p == '\r' || *p == '\t') clean.push_back(' ');
        else clean.push_back(*p);
    }
    char line[512];
    int len = snprintf(line, sizeof(line), "%llu\t%d\t%d\t%s\n", (unsigned long long)g_shm->frame_seq, x, y, clean.c_str());
    if (len > 0) {
        cardputer_ring_write(
            &g_shm->text_ring.head,
            &g_shm->text_ring.tail,
            g_shm->text_ring.data,
            CARDPUTER_TEXT_RING_SIZE,
            reinterpret_cast<const uint8_t *>(line),
            (uint32_t)std::min<int>(len, (int)sizeof(line) - 1)
        );
    }
}

extern "C" void native_hal_record_clear(void) {
    if (!g_shm) return;
    const char *msg = "__CLEAR__\n";
    cardputer_ring_write(
        &g_shm->text_ring.head,
        &g_shm->text_ring.tail,
        g_shm->text_ring.data,
        CARDPUTER_TEXT_RING_SIZE,
        reinterpret_cast<const uint8_t *>(msg),
        (uint32_t)strlen(msg)
    );
}

/* ---------------- String ---------------- */

String::String(unsigned char val, unsigned char base) : _s(int_to_base(val, false, base)) {}
String::String(int val, unsigned char base)
    : _s(int_to_base(val < 0 && base == 10 ? (unsigned long long)(-(long long)val) : (unsigned int)val, val < 0, base)) {}
String::String(unsigned int val, unsigned char base) : _s(int_to_base(val, false, base)) {}
String::String(long val, unsigned char base)
    : _s(int_to_base(val < 0 && base == 10 ? (unsigned long long)(-(long long)val) : (unsigned long)val, val < 0, base)) {}
String::String(unsigned long val, unsigned char base) : _s(int_to_base(val, false, base)) {}
String::String(long long val, unsigned char base)
    : _s(int_to_base(val < 0 && base == 10 ? (unsigned long long)(-val) : (unsigned long long)val, val < 0, base)) {}
String::String(unsigned long long val, unsigned char base) : _s(int_to_base(val, false, base)) {}

String::String(float val, unsigned int decimalPlaces) : String((double)val, decimalPlaces) {}
String::String(double val, unsigned int decimalPlaces) {
    char buf[64];
    snprintf(buf, sizeof(buf), "%.*f", (int)std::min(decimalPlaces, 16u), val);
    _s = buf;
}

void String::getBytes(unsigned char *buf, unsigned int bufsize, unsigned int index) const {
    if (!buf || bufsize == 0) return;
    if (index >= _s.size()) {
        buf[0] = 0;
        return;
    }
    size_t n = std::min<size_t>(bufsize - 1, _s.size() - index);
    memcpy(buf, _s.data() + index, n);
    buf[n] = 0;
}

void String::toCharArray(char *buf, unsigned int bufsize, unsigned int index) const {
    getBytes(reinterpret_cast<unsigned char *>(buf), bufsize, index);
}

bool String::equalsIgnoreCase(const String &s) const {
    if (_s.size() != s._s.size()) return false;
    for (size_t i = 0; i < _s.size(); ++i) {
        if (std::tolower((unsigned char)_s[i]) != std::tolower((unsigned char)s._s[i])) return false;
    }
    return true;
}

bool String::startsWith(const String &prefix, unsigned int offset) const {
    if (offset > _s.size() || prefix._s.size() > _s.size() - offset) return false;
    return _s.compare(offset, prefix._s.size(), prefix._s) == 0;
}

bool String::endsWith(const String &suffix) const {
    if (suffix._s.size() > _s.size()) return false;
    return _s.compare(_s.size() - suffix._s.size(), suffix._s.size(), suffix._s) == 0;
}

int String::indexOf(char ch, unsigned int fromIndex) const {
    if (fromIndex >= _s.size()) return -1;
    auto p = _s.find(ch, fromIndex);
    return p == std::string::npos ? -1 : (int)p;
}

int String::indexOf(const String &str, unsigned int fromIndex) const {
    if (fromIndex >= _s.size()) return str._s.empty() && fromIndex == _s.size() ? (int)fromIndex : -1;
    auto p = _s.find(str._s, fromIndex);
    return p == std::string::npos ? -1 : (int)p;
}

int String::lastIndexOf(char ch) const {
    auto p = _s.rfind(ch);
    return p == std::string::npos ? -1 : (int)p;
}

int String::lastIndexOf(char ch, unsigned int fromIndex) const {
    if (_s.empty()) return -1;
    auto p = _s.rfind(ch, fromIndex);
    return p == std::string::npos ? -1 : (int)p;
}

int String::lastIndexOf(const String &str) const {
    auto p = _s.rfind(str._s);
    return p == std::string::npos ? -1 : (int)p;
}

int String::lastIndexOf(const String &str, unsigned int fromIndex) const {
    if (_s.empty()) return -1;
    auto p = _s.rfind(str._s, fromIndex);
    return p == std::string::npos ? -1 : (int)p;
}

String String::substring(unsigned int beginIndex) const {
    if (beginIndex >= _s.size()) return String();
    return String(_s.substr(beginIndex));
}

String String::substring(unsigned int beginIndex, unsigned int endIndex) const {
    if (beginIndex > endIndex) std::swap(beginIndex, endIndex);
    if (beginIndex >= _s.size()) return String();
    endIndex = std::min<unsigned int>(endIndex, (unsigned int)_s.size());
    return String(_s.substr(beginIndex, endIndex - beginIndex));
}

void String::replace(char find, char repl) {
    std::replace(_s.begin(), _s.end(), find, repl);
}

void String::replace(const String &find, const String &repl) {
    if (find._s.empty()) return;
    size_t pos = 0;
    while ((pos = _s.find(find._s, pos)) != std::string::npos) {
        _s.replace(pos, find._s.size(), repl._s);
        pos += repl._s.size();
    }
}

void String::remove(unsigned int index) {
    if (index < _s.size()) _s.erase(index);
}

void String::remove(unsigned int index, unsigned int count) {
    if (index < _s.size()) _s.erase(index, count);
}

void String::toLowerCase() {
    for (char &c : _s) c = (char)std::tolower((unsigned char)c);
}

void String::toUpperCase() {
    for (char &c : _s) c = (char)std::toupper((unsigned char)c);
}

void String::trim() {
    size_t start = 0;
    while (start < _s.size() && std::isspace((unsigned char)_s[start])) start++;
    size_t end = _s.size();
    while (end > start && std::isspace((unsigned char)_s[end - 1])) end--;
    _s = _s.substr(start, end - start);
}

long String::toInt() const { return std::strtol(_s.c_str(), nullptr, 10); }
float String::toFloat() const { return std::strtof(_s.c_str(), nullptr); }
double String::toDouble() const { return std::strtod(_s.c_str(), nullptr); }

/* ---------------- Print & Stream ---------------- */

size_t Print::write(const uint8_t *buffer, size_t size) {
    size_t n = 0;
    for (size_t i = 0; i < size; ++i) {
        if (write(buffer[i])) n++;
        else break;
    }
    return n;
}

size_t Print::print(const String &s) { return write(s.c_str(), s.length()); }
size_t Print::print(const char *str) { return write(str); }
size_t Print::print(char c) { return write((uint8_t)c); }
size_t Print::print(unsigned char b, int base) { return print(String(b, (unsigned char)base)); }
size_t Print::print(int n, int base) { return print(String(n, (unsigned char)base)); }
size_t Print::print(unsigned int n, int base) { return print(String(n, (unsigned char)base)); }
size_t Print::print(long n, int base) { return print(String(n, (unsigned char)base)); }
size_t Print::print(unsigned long n, int base) { return print(String(n, (unsigned char)base)); }
size_t Print::print(long long n, int base) { return print(String(n, (unsigned char)base)); }
size_t Print::print(unsigned long long n, int base) { return print(String(n, (unsigned char)base)); }
size_t Print::print(double n, int digits) { return print(String(n, (unsigned int)std::max(0, digits))); }
size_t Print::print(const Printable &x) { return x.printTo(*this); }

size_t Print::println(void) { return write("\r\n", 2); }
size_t Print::println(const String &s) { return print(s) + println(); }
size_t Print::println(const char *str) { return print(str) + println(); }
size_t Print::println(char c) { return print(c) + println(); }
size_t Print::println(unsigned char b, int base) { return print(b, base) + println(); }
size_t Print::println(int n, int base) { return print(n, base) + println(); }
size_t Print::println(unsigned int n, int base) { return print(n, base) + println(); }
size_t Print::println(long n, int base) { return print(n, base) + println(); }
size_t Print::println(unsigned long n, int base) { return print(n, base) + println(); }
size_t Print::println(long long n, int base) { return print(n, base) + println(); }
size_t Print::println(unsigned long long n, int base) { return print(n, base) + println(); }
size_t Print::println(double n, int digits) { return print(n, digits) + println(); }
size_t Print::println(const Printable &x) { return print(x) + println(); }

size_t Print::vprintf(const char *format, va_list arg) {
    char stack_buf[512];
    va_list copy;
    va_copy(copy, arg);
    int len = vsnprintf(stack_buf, sizeof(stack_buf), format, copy);
    va_end(copy);
    if (len < 0) return 0;
    if ((size_t)len < sizeof(stack_buf)) {
        return write(reinterpret_cast<const uint8_t *>(stack_buf), (size_t)len);
    }
    std::vector<char> dyn((size_t)len + 1);
    vsnprintf(dyn.data(), dyn.size(), format, arg);
    return write(reinterpret_cast<const uint8_t *>(dyn.data()), (size_t)len);
}

size_t Print::printf(const char *format, ...) {
    va_list arg;
    va_start(arg, format);
    size_t n = vprintf(format, arg);
    va_end(arg);
    return n;
}

size_t Stream::readBytes(char *buffer, size_t length) {
    size_t count = 0;
    unsigned long start = millis();
    while (count < length && (millis() - start <= _timeout)) {
        int c = read();
        if (c >= 0) {
            buffer[count++] = (char)c;
        } else {
            delay(1);
        }
    }
    return count;
}

size_t Stream::readBytesUntil(char terminator, char *buffer, size_t length) {
    size_t count = 0;
    unsigned long start = millis();
    while (count < length && (millis() - start <= _timeout)) {
        int c = read();
        if (c >= 0) {
            if ((char)c == terminator) break;
            buffer[count++] = (char)c;
        } else {
            delay(1);
        }
    }
    return count;
}

String Stream::readString() {
    String ret;
    unsigned long start = millis();
    while (millis() - start <= _timeout) {
        int c = read();
        if (c >= 0) {
            ret += (char)c;
            start = millis();
        } else {
            if (!ret.isEmpty()) break;
            delay(1);
        }
    }
    return ret;
}

String Stream::readStringUntil(char terminator) {
    String ret;
    unsigned long start = millis();
    while (millis() - start <= _timeout) {
        int c = read();
        if (c >= 0) {
            if ((char)c == terminator) break;
            ret += (char)c;
        } else {
            delay(1);
        }
    }
    return ret;
}

long Stream::parseInt() { return readString().toInt(); }
float Stream::parseFloat() { return readString().toFloat(); }

/* ---------------- IPAddress & HardwareSerial ---------------- */

bool IPAddress::fromString(const char *address) {
    if (!address) return false;
    unsigned int a = 0, b = 0, c = 0, d = 0;
    if (sscanf(address, "%u.%u.%u.%u", &a, &b, &c, &d) == 4 && a <= 255 && b <= 255 && c <= 255 && d <= 255) {
        _bytes[0] = (uint8_t)a;
        _bytes[1] = (uint8_t)b;
        _bytes[2] = (uint8_t)c;
        _bytes[3] = (uint8_t)d;
        return true;
    }
    return false;
}

String IPAddress::toString() const {
    char buf[24];
    snprintf(buf, sizeof(buf), "%u.%u.%u.%u", _bytes[0], _bytes[1], _bytes[2], _bytes[3]);
    return String(buf);
}

void HardwareSerial::begin(unsigned long baud, uint32_t config, int8_t rxPin, int8_t txPin, bool invert) {
    (void)baud;
    (void)config;
    (void)rxPin;
    (void)txPin;
    (void)invert;
}

int HardwareSerial::available() {
    native_hal_poll_shm_inputs();
    std::lock_guard<std::mutex> lk(g_serial_rx_mtx);
    auto &q = (_uart_num >= 1) ? g_serial1_rx : g_serial0_rx;
    return (int)q.size();
}

int HardwareSerial::read() {
    native_hal_poll_shm_inputs();
    std::lock_guard<std::mutex> lk(g_serial_rx_mtx);
    auto &q = (_uart_num >= 1) ? g_serial1_rx : g_serial0_rx;
    if (q.empty()) return -1;
    uint8_t b = q.front();
    q.pop_front();
    return b;
}

int HardwareSerial::peek() {
    native_hal_poll_shm_inputs();
    std::lock_guard<std::mutex> lk(g_serial_rx_mtx);
    auto &q = (_uart_num >= 1) ? g_serial1_rx : g_serial0_rx;
    return q.empty() ? -1 : q.front();
}

size_t HardwareSerial::write(uint8_t b) {
    return write(&b, 1);
}

size_t HardwareSerial::write(const uint8_t *buffer, size_t size) {
    if (_uart_num == 0 && g_shm && buffer && size > 0) {
        cardputer_ring_write(
            &g_shm->serial_tx_ring.head,
            &g_shm->serial_tx_ring.tail,
            g_shm->serial_tx_ring.data,
            CARDPUTER_SERIAL_TX_RING_SIZE,
            buffer,
            (uint32_t)size
        );
    }
    return size;
}

/* ---------------- Timing, GPIO & Interrupts ---------------- */

unsigned long millis(void) {
    auto now = std::chrono::steady_clock::now();
    return (unsigned long)std::chrono::duration_cast<std::chrono::milliseconds>(now - g_start_time).count();
}

unsigned long micros(void) {
    auto now = std::chrono::steady_clock::now();
    return (unsigned long)std::chrono::duration_cast<std::chrono::microseconds>(now - g_start_time).count();
}

void delay(uint32_t ms) {
    vTaskDelay(pdMS_TO_TICKS(ms));
}

void delayMicroseconds(uint32_t us) {
    if (us >= 1000) {
        std::this_thread::sleep_for(std::chrono::microseconds(us));
    }
}

void yield(void) {
    native_hal_poll_shm_inputs();
    native_freertos_safepoint();
}

void pinMode(uint8_t pin, uint8_t mode) {
    if (pin < kMaxGpios) {
        g_gpios[pin].mode = mode;
    }
}

void digitalWrite(uint8_t pin, uint8_t val) {
    if (pin < kMaxGpios) {
        g_gpios[pin].out_level = (val != 0) ? HIGH : LOW;
        if (!g_adv_profile && (pin == 8 || pin == 9 || pin == 11)) {
            update_std_matrix_inputs();
        }
    }
}

int digitalRead(uint8_t pin) {
    native_hal_poll_shm_inputs();
    if (pin >= kMaxGpios) return HIGH;
    if ((g_gpios[pin].mode & OUTPUT) == OUTPUT && pin != 0 && pin != 11) {
        return g_gpios[pin].out_level;
    }
    return g_gpios[pin].ext_in_level;
}

extern "C" int gpio_set_level(gpio_num_t gpio_num, uint32_t level) {
    if (gpio_num >= 0 && gpio_num < kMaxGpios) {
        digitalWrite((uint8_t)gpio_num, level ? HIGH : LOW);
    }
    return 0;
}

extern "C" int gpio_get_level(gpio_num_t gpio_num) {
    if (gpio_num >= 0 && gpio_num < kMaxGpios) {
        return digitalRead((uint8_t)gpio_num);
    }
    return HIGH;
}

extern "C" int gpio_reset_pin(gpio_num_t gpio_num) {
    if (gpio_num >= 0 && gpio_num < kMaxGpios) g_gpios[gpio_num].mode = INPUT;
    return 0;
}

extern "C" int gpio_set_direction(gpio_num_t gpio_num, int mode) {
    if (gpio_num >= 0 && gpio_num < kMaxGpios) {
        g_gpios[gpio_num].mode = (mode == 2) ? OUTPUT : INPUT;
    }
    return 0;
}

extern "C" int gpio_set_pull_mode(gpio_num_t gpio_num, int pull) {
    (void)gpio_num;
    (void)pull;
    return 0;
}

uint16_t analogRead(uint8_t pin) {
    /* Cardputer battery ADC on GPIO 10 uses 2:1 divider relative to 3300 mV 12-bit scale */
    uint32_t mv = analogReadMilliVolts(pin);
    uint32_t raw = (mv * 4095u) / 3300u;
    return (uint16_t)std::min<uint32_t>(4095u, raw);
}

uint32_t analogReadMilliVolts(uint8_t pin) {
    if (pin == 10 && g_shm) {
        return g_shm->battery_mv / 2u;
    }
    return 2060u;
}

void analogReadResolution(uint8_t bits) { (void)bits; }
void analogSetAttenuation(uint8_t attenuation) { (void)attenuation; }

void analogWrite(uint8_t pin, int value) {
    if (pin == 38 && g_shm) {
        g_shm->backlight = (uint8_t)std::clamp(value, 0, 255);
    }
}

void attachInterrupt(uint8_t pin, void (*isr)(void), int mode) {
    if (pin < kMaxGpios) {
        g_gpios[pin].isr_noarg = isr;
        g_gpios[pin].isr_arg = nullptr;
        g_gpios[pin].isr_ctx = nullptr;
        g_gpios[pin].isr_mode = mode;
    }
}

void attachInterruptArg(uint8_t pin, void (*isr)(void *), void *arg, int mode) {
    if (pin < kMaxGpios) {
        g_gpios[pin].isr_arg = isr;
        g_gpios[pin].isr_noarg = nullptr;
        g_gpios[pin].isr_ctx = arg;
        g_gpios[pin].isr_mode = mode;
    }
}

void detachInterrupt(uint8_t pin) {
    if (pin < kMaxGpios) {
        g_gpios[pin].isr_noarg = nullptr;
        g_gpios[pin].isr_arg = nullptr;
        g_gpios[pin].isr_ctx = nullptr;
        g_gpios[pin].isr_mode = 0;
    }
}

double ledcSetup(uint8_t chan, double freq, uint8_t bit_num) {
    (void)chan;
    (void)bit_num;
    return freq;
}
void ledcAttachPin(uint8_t pin, uint8_t chan) { (void)pin; (void)chan; }
bool ledcAttach(uint8_t pin, uint32_t freq, uint8_t resolution) {
    (void)pin; (void)freq; (void)resolution;
    return true;
}
bool ledcDetach(uint8_t pin) { (void)pin; return true; }
void ledcDetachPin(uint8_t pin) { (void)pin; }
void ledcWrite(uint8_t chan_or_pin, uint32_t duty) {
    if (chan_or_pin == 38 && g_shm) g_shm->backlight = (uint8_t)std::min<uint32_t>(255u, duty);
}
uint32_t ledcWriteTone(uint8_t chan, uint32_t freq) { (void)chan; return freq; }
void tone(uint8_t pin, unsigned int frequency, unsigned long duration) {
    (void)pin; (void)frequency; (void)duration;
}
void noTone(uint8_t pin) { (void)pin; }

long random(long howbig) {
    if (howbig <= 0) return 0;
    return std::rand() % howbig;
}

long random(long howsmall, long howbig) {
    if (howsmall >= howbig) return howsmall;
    return howsmall + random(howbig - howsmall);
}

void randomSeed(unsigned long seed) { std::srand((unsigned int)seed); }

long map(long x, long in_min, long in_max, long out_min, long out_max) {
    if (in_max == in_min) return out_min;
    return (x - in_min) * (out_max - out_min) / (in_max - in_min) + out_min;
}

/* Intercept settimeofday so firmware RTC init never mutates host macOS wall clock when run as root */
extern "C" int settimeofday(const struct timeval *tp, const struct timezone *tzp) {
    (void)tp;
    (void)tzp;
    return 0;
}
