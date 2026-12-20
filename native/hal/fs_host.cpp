#include "FS.h"
#include "LittleFS.h"
#include "Preferences.h"
#include "SD.h"
#include "SPI.h"
#include "native_hal.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

SPIClass SPI(FSPI);

namespace fs_std = std::filesystem;

namespace fs {

class FSImpl {
public:
    enum Kind { KIND_SD, KIND_LFS };
    Kind kind;
    bool mounted = false;

    explicit FSImpl(Kind k) : kind(k) {}

    std::string rootDir() const {
        const char *r = (kind == KIND_SD) ? native_hal_get_sd_dir() : native_hal_get_lfs_dir();
        return r ? std::string(r) : std::string();
    }

    fs_std::path resolve(const char *rel) const {
        std::string root = rootDir();
        if (root.empty() || !rel) return {};
        std::string p(rel);
        while (!p.empty() && p.front() == '/') p.erase(p.begin());
        fs_std::path base = fs_std::weakly_canonical(fs_std::path(root));
        fs_std::path full = fs_std::weakly_canonical(base / p);
        /* Prevent escaping root directory (including sibling-prefix bypasses like /tmp/sd2) */
        std::string b_str = base.string();
        std::string f_str = full.string();
        bool inside = (f_str == b_str) ||
                      (f_str.size() > b_str.size() &&
                       f_str.compare(0, b_str.size(), b_str) == 0 &&
                       f_str[b_str.size()] == '/');
        if (!inside) {
            return base;
        }
        return full;
    }
};

class FileImpl {
public:
    std::shared_ptr<FSImpl> fs_owner;
    fs_std::path host_path;
    std::string virt_path;
    std::string base_name;
    FILE *fp = nullptr;
    bool is_dir = false;
    std::vector<fs_std::path> dir_entries;
    size_t dir_idx = 0;

    ~FileImpl() {
        if (fp) {
            fclose(fp);
            fp = nullptr;
        }
    }
};

static std::string normalize_virt_path(const char *p) {
    if (!p || !p[0]) return "/";
    std::string s(p);
    if (s.front() != '/') s.insert(s.begin(), '/');
    while (s.size() > 1 && s.back() == '/') s.pop_back();
    return s;
}

static std::shared_ptr<FileImpl> open_impl(const std::shared_ptr<FSImpl> &owner, const char *path, const char *mode, bool create) {
    if (!owner || !owner->mounted || !path || !path[0]) return nullptr;
    fs_std::path hp = owner->resolve(path);
    if (hp.empty()) return nullptr;

    std::error_code ec;
    std::string m = mode ? mode : FILE_READ;
    bool wants_write = (m.find('w') != std::string::npos || m.find('a') != std::string::npos || m.find('+') != std::string::npos);

    if (fs_std::is_directory(hp, ec)) {
        auto impl = std::make_shared<FileImpl>();
        impl->fs_owner = owner;
        impl->host_path = hp;
        impl->virt_path = normalize_virt_path(path);
        impl->base_name = hp.filename().string();
        if (impl->virt_path == "/") impl->base_name = "/";
        impl->is_dir = true;
        for (const auto &entry : fs_std::directory_iterator(hp, ec)) {
            std::string fn = entry.path().filename().string();
            if (fn == ".raw_sd_card.bin" || fn == ".raw_sd_sectors") continue;
            impl->dir_entries.push_back(entry.path());
        }
        std::sort(impl->dir_entries.begin(), impl->dir_entries.end());
        return impl;
    }

    if (create || wants_write) {
        fs_std::create_directories(hp.parent_path(), ec);
    }

    const char *fmode = "rb";
    if (m == "w") fmode = "w+b";
    else if (m == "a") fmode = "a+b";
    else if (m == "r+") fmode = "r+b";
    else if (m == "w+") fmode = "w+b";
    else if (create && !fs_std::exists(hp, ec)) fmode = "w+b";

    FILE *f = fopen(hp.c_str(), fmode);
    if (!f) return nullptr;

    auto impl = std::make_shared<FileImpl>();
    impl->fs_owner = owner;
    impl->host_path = hp;
    impl->virt_path = normalize_virt_path(path);
    impl->base_name = hp.filename().string();
    impl->fp = f;
    impl->is_dir = false;
    return impl;
}

size_t File::write(uint8_t b) { return write(&b, 1); }

size_t File::write(const uint8_t *buf, size_t size) {
    if (!_p || !_p->fp || !buf || size == 0) return 0;
    return fwrite(buf, 1, size, _p->fp);
}

int File::available() {
    if (!_p || !_p->fp) return 0;
    size_t sz = this->size();
    size_t pos = this->position();
    return (sz > pos) ? (int)(sz - pos) : 0;
}

int File::read() {
    if (!_p || !_p->fp) return -1;
    int c = fgetc(_p->fp);
    return (c == EOF) ? -1 : c;
}

int File::peek() {
    if (!_p || !_p->fp) return -1;
    int c = fgetc(_p->fp);
    if (c != EOF) ungetc(c, _p->fp);
    return (c == EOF) ? -1 : c;
}

void File::flush() {
    if (_p && _p->fp) fflush(_p->fp);
}

size_t File::read(uint8_t *buf, size_t size) {
    if (!_p || !_p->fp || !buf || size == 0) return 0;
    return fread(buf, 1, size, _p->fp);
}

bool File::seek(uint32_t pos, SeekMode mode) {
    if (!_p || !_p->fp) return false;
    int whence = SEEK_SET;
    if (mode == SeekCur) whence = SEEK_CUR;
    else if (mode == SeekEnd) whence = SEEK_END;
    return fseek(_p->fp, (long)pos, whence) == 0;
}

size_t File::position() const {
    if (!_p || !_p->fp) return 0;
    long p = ftell(_p->fp);
    return p >= 0 ? (size_t)p : 0;
}

size_t File::size() const {
    if (!_p) return 0;
    if (_p->fp) {
        long cur = ftell(_p->fp);
        fseek(_p->fp, 0, SEEK_END);
        long end = ftell(_p->fp);
        fseek(_p->fp, cur >= 0 ? cur : 0, SEEK_SET);
        return end >= 0 ? (size_t)end : 0;
    }
    std::error_code ec;
    auto sz = fs_std::file_size(_p->host_path, ec);
    return ec ? 0 : (size_t)sz;
}

void File::close() {
    _p.reset();
}

File::operator bool() const {
    return _p != nullptr && (_p->fp != nullptr || _p->is_dir);
}

time_t File::getLastWrite() {
    if (!_p) return 0;
    struct stat st{};
    if (stat(_p->host_path.c_str(), &st) == 0) return st.st_mtime;
    return 0;
}

const char *File::path() const {
    return _p ? _p->virt_path.c_str() : "";
}

const char *File::name() const {
    return _p ? _p->base_name.c_str() : "";
}

boolean File::isDirectory(void) {
    return _p && _p->is_dir;
}

File File::openNextFile(const char *mode) {
    if (!_p || !_p->is_dir || _p->dir_idx >= _p->dir_entries.size()) return File();
    fs_std::path next_hp = _p->dir_entries[_p->dir_idx++];
    std::string child_virt = (_p->virt_path == "/") ? ("/" + next_hp.filename().string())
                                                    : (_p->virt_path + "/" + next_hp.filename().string());
    return File(open_impl(_p->fs_owner, child_virt.c_str(), mode, false));
}

String File::getNextFileName(void) {
    bool dummy = false;
    return getNextFileName(&dummy);
}

String File::getNextFileName(bool *isDir) {
    if (!_p || !_p->is_dir || _p->dir_idx >= _p->dir_entries.size()) return String("");
    fs_std::path next_hp = _p->dir_entries[_p->dir_idx++];
    std::error_code ec;
    if (isDir) *isDir = fs_std::is_directory(next_hp, ec);
    std::string child_virt = (_p->virt_path == "/") ? ("/" + next_hp.filename().string())
                                                    : (_p->virt_path + "/" + next_hp.filename().string());
    return String(child_virt.c_str());
}

void File::rewindDirectory(void) {
    if (_p && _p->is_dir) _p->dir_idx = 0;
}

/* ---------------- FS ---------------- */

File FS::open(const char *path, const char *mode, const bool create) {
    return File(open_impl(_impl, path, mode, create));
}

bool FS::exists(const char *path) {
    if (!_impl || !_impl->mounted || !path || !path[0]) return false;
    fs_std::path hp = _impl->resolve(path);
    std::error_code ec;
    return !hp.empty() && fs_std::exists(hp, ec);
}

bool FS::remove(const char *path) {
    if (!_impl || !_impl->mounted || !path || !path[0]) return false;
    fs_std::path hp = _impl->resolve(path);
    std::error_code ec;
    return !hp.empty() && !fs_std::is_directory(hp, ec) && fs_std::remove(hp, ec);
}

bool FS::rename(const char *pathFrom, const char *pathTo) {
    if (!_impl || !_impl->mounted || !pathFrom || !pathTo) return false;
    fs_std::path h1 = _impl->resolve(pathFrom);
    fs_std::path h2 = _impl->resolve(pathTo);
    if (h1.empty() || h2.empty()) return false;
    std::error_code ec;
    fs_std::create_directories(h2.parent_path(), ec);
    fs_std::rename(h1, h2, ec);
    return !ec;
}

bool FS::mkdir(const char *path) {
    if (!_impl || !_impl->mounted || !path) return false;
    fs_std::path hp = _impl->resolve(path);
    if (hp.empty()) return false;
    std::error_code ec;
    if (fs_std::is_directory(hp, ec)) return true;
    return fs_std::create_directories(hp, ec) || fs_std::is_directory(hp, ec);
}

bool FS::rmdir(const char *path) {
    if (!_impl || !_impl->mounted || !path) return false;
    fs_std::path hp = _impl->resolve(path);
    std::error_code ec;
    return !hp.empty() && fs_std::is_directory(hp, ec) && fs_std::remove(hp, ec);
}

static uint64_t compute_dir_used(const std::string &dir) {
    if (dir.empty()) return 0;
    std::error_code ec;
    uint64_t sum = 0;
    for (const auto &entry : fs_std::recursive_directory_iterator(dir, ec)) {
        if (entry.is_regular_file(ec)) {
            std::string fn = entry.path().filename().string();
            if (fn == ".raw_sd_card.bin" || fn == ".raw_sd_sectors") continue;
            sum += entry.file_size(ec);
        }
    }
    return sum;
}

static uint32_t read_native_sd_total_sectors(const std::string &dir) {
    if (dir.empty()) return 0;
    fs_std::path sp = fs_std::path(dir) / ".raw_sd_sectors";
    std::error_code ec;
    if (fs_std::exists(sp, ec)) {
        std::ifstream ifs(sp);
        uint64_t v = 0;
        if (ifs >> v && v > 0 && v <= 0xFFFFFFFFULL) {
            return (uint32_t)v;
        }
    }
    return 131072U; // Default 64 MiB (131,072 * 512 B)
}

static bool native_raw_image_has_valid_fat(const fs_std::path &raw_bin) {
    int fd = ::open(raw_bin.c_str(), O_RDONLY);
    if (fd < 0) return false;
    uint8_t lba0[512] = {0};
    ssize_t r0 = ::pread(fd, lba0, 512, 0);
    if (r0 != 512 || lba0[510] != 0x55 || lba0[511] != 0xAA) {
        ::close(fd);
        return false;
    }
    if (memcmp(lba0 + 82, "FAT32   ", 8) == 0 || memcmp(lba0 + 54, "FAT1", 4) == 0) {
        ::close(fd);
        return true;
    }
    for (int i = 0; i < 4; ++i) {
        const uint8_t *pe = lba0 + 446 + i * 16;
        uint8_t pt = pe[4];
        if (pt == 0x0B || pt == 0x0C || pt == 0x0E || pt == 0x06 || pt == 0x04 || pt == 0x01) {
            uint32_t partStart = (uint32_t)pe[8] | ((uint32_t)pe[9] << 8) |
                                 ((uint32_t)pe[10] << 16) | ((uint32_t)pe[11] << 24);
            uint8_t vbr[512] = {0};
            ssize_t rv = ::pread(fd, vbr, 512, (off_t)partStart * 512);
            ::close(fd);
            if (rv != 512 || vbr[510] != 0x55 || vbr[511] != 0xAA) return false;
            return (memcmp(vbr + 82, "FAT32   ", 8) == 0 || memcmp(vbr + 54, "FAT1", 4) == 0);
        }
    }
    ::close(fd);
    return false;
}

/* ---------------- SDFS & LittleFSFS ---------------- */

SDFS::SDFS() : FS(std::make_shared<FSImpl>(FSImpl::KIND_SD)) {}

bool SDFS::begin(uint8_t ssPin, SPIClass &spi, uint32_t frequency, const char *mountpoint, uint8_t max_files, bool format_if_empty) {
    (void)ssPin; (void)spi; (void)frequency; (void)mountpoint; (void)max_files; (void)format_if_empty;
    const char *dir = native_hal_get_sd_dir();
    if (!dir || !dir[0]) {
        _mounted = false;
        _impl->mounted = false;
        if (auto *shm = native_hal_get_shm()) shm->flags &= ~CARDPUTER_FLAG_SD_MOUNTED;
        return false;
    }
    std::error_code ec;
    fs_std::create_directories(dir, ec);
    fs_std::path raw_bin = fs_std::path(dir) / ".raw_sd_card.bin";
    if (fs_std::exists(raw_bin, ec) && !native_raw_image_has_valid_fat(raw_bin)) {
        _mounted = false;
        _impl->mounted = false;
        if (auto *shm = native_hal_get_shm()) shm->flags &= ~CARDPUTER_FLAG_SD_MOUNTED;
        return false;
    }
    _mounted = fs_std::is_directory(dir, ec);
    _impl->mounted = _mounted;
    if (auto *shm = native_hal_get_shm()) {
        if (_mounted) shm->flags |= CARDPUTER_FLAG_SD_MOUNTED;
        else shm->flags &= ~CARDPUTER_FLAG_SD_MOUNTED;
    }
    return _mounted;
}

void SDFS::end() {
    _mounted = false;
    _impl->mounted = false;
    if (auto *shm = native_hal_get_shm()) shm->flags &= ~CARDPUTER_FLAG_SD_MOUNTED;
}

sdcard_type_t SDFS::cardType() {
    return (_impl && _impl->mounted && native_hal_get_sd_dir()) ? CARD_SDHC : CARD_NONE;
}

uint64_t SDFS::cardSize() {
    const char *dir = native_hal_get_sd_dir();
    if (!_impl || !_impl->mounted || !dir || !dir[0]) return 0ULL;
    return (uint64_t)read_native_sd_total_sectors(dir) * 512ULL;
}

uint64_t SDFS::totalBytes() { return cardSize(); }
uint64_t SDFS::usedBytes() { return (_impl && _impl->mounted) ? compute_dir_used(_impl->rootDir()) : 0ULL; }

bool SDFS::readRAW(uint8_t *buffer, uint32_t sector) {
    if (!buffer || !_impl || !_impl->mounted) return false;
    const char *dir = native_hal_get_sd_dir();
    if (!dir || !dir[0]) return false;
    uint32_t total = read_native_sd_total_sectors(dir);
    if (sector >= total) return false;
    memset(buffer, 0, 512);
    fs_std::path raw_bin = fs_std::path(dir) / ".raw_sd_card.bin";
    std::error_code ec;
    if (!fs_std::exists(raw_bin, ec)) {
        if (sector == 0) {
            buffer[446 + 4] = 0x0C;
            buffer[446 + 8] = 0x00;
            buffer[446 + 9] = 0x08;
            buffer[510] = 0x55;
            buffer[511] = 0xAA;
        } else if (sector == 2048) {
            buffer[13] = 8;
            memcpy(buffer + 82, "FAT32   ", 8);
            buffer[510] = 0x55;
            buffer[511] = 0xAA;
        }
        return true;
    }
    uint64_t fsz = fs_std::file_size(raw_bin, ec);
    uint64_t off = (uint64_t)sector * 512ULL;
    if (off >= fsz) return true;
    int fd = ::open(raw_bin.c_str(), O_RDONLY);
    if (fd < 0) return false;
    ssize_t r = ::pread(fd, buffer, 512, (off_t)off);
    ::close(fd);
    return r >= 0;
}

bool SDFS::writeRAW(uint8_t *buffer, uint32_t sector) {
    if (!buffer || !_impl || !_impl->mounted) return false;
    const char *dir = native_hal_get_sd_dir();
    if (!dir || !dir[0]) return false;
    uint32_t total = read_native_sd_total_sectors(dir);
    if (sector >= total) return false;
    fs_std::path raw_bin = fs_std::path(dir) / ".raw_sd_card.bin";
    std::error_code ec;
    if (!fs_std::exists(raw_bin, ec)) return true;
    uint64_t fsz = fs_std::file_size(raw_bin, ec);
    uint64_t off = (uint64_t)sector * 512ULL;
    if (off + 512ULL <= fsz) {
        int fd = ::open(raw_bin.c_str(), O_RDWR);
        if (fd < 0) return false;
        ssize_t w = ::pwrite(fd, buffer, 512, (off_t)off);
        ::close(fd);
        return w == 512;
    }
    return true;
}

LittleFSFS::LittleFSFS() : FS(std::make_shared<FSImpl>(FSImpl::KIND_LFS)) {}

bool LittleFSFS::begin(bool formatOnFail, const char *basePath, uint8_t maxOpenFiles, const char *partitionLabel) {
    (void)formatOnFail; (void)basePath; (void)maxOpenFiles; (void)partitionLabel;
    const char *dir = native_hal_get_lfs_dir();
    if (!dir || !dir[0]) return false;
    std::error_code ec;
    fs_std::create_directories(dir, ec);
    _mounted = fs_std::is_directory(dir, ec);
    _impl->mounted = _mounted;
    return _mounted;
}

bool LittleFSFS::format() {
    const char *dir = native_hal_get_lfs_dir();
    if (!dir || !dir[0]) return false;
    std::error_code ec;
    for (const auto &entry : fs_std::directory_iterator(dir, ec)) {
        fs_std::remove_all(entry.path(), ec);
    }
    return true;
}

size_t LittleFSFS::totalBytes() { return 3U * 1024U * 1024U; /* 0x300000 in custom_8Mb.csv */ }
size_t LittleFSFS::usedBytes() { return (_impl && _impl->mounted) ? (size_t)compute_dir_used(_impl->rootDir()) : 0U; }
void LittleFSFS::end() {
    _mounted = false;
    _impl->mounted = false;
}

} // namespace fs

fs::SDFS SD;
fs::LittleFSFS LittleFS;

/* ---------------- Preferences (NVS in memory) ---------------- */

namespace {
std::mutex g_prefs_mtx;
std::map<std::string, std::map<std::string, std::vector<uint8_t>>> g_prefs_store;
} // namespace

bool Preferences::begin(const char *name, bool readOnly, const char *partition_label) {
    (void)partition_label;
    if (!name) return false;
    _ns = name;
    _readOnly = readOnly;
    _opened = true;
    return true;
}

void Preferences::end() { _opened = false; }

bool Preferences::clear() {
    if (!_opened || _readOnly) return false;
    std::lock_guard<std::mutex> lk(g_prefs_mtx);
    g_prefs_store[_ns].clear();
    return true;
}

bool Preferences::remove(const char *key) {
    if (!_opened || _readOnly || !key) return false;
    std::lock_guard<std::mutex> lk(g_prefs_mtx);
    return g_prefs_store[_ns].erase(key) > 0;
}

bool Preferences::isKey(const char *key) {
    if (!_opened || !key) return false;
    std::lock_guard<std::mutex> lk(g_prefs_mtx);
    auto it = g_prefs_store.find(_ns);
    return it != g_prefs_store.end() && it->second.find(key) != it->second.end();
}

size_t Preferences::putBytes(const char *key, const void *value, size_t len) {
    if (!_opened || _readOnly || !key || (!value && len > 0)) return 0;
    std::lock_guard<std::mutex> lk(g_prefs_mtx);
    const auto *p = static_cast<const uint8_t *>(value);
    g_prefs_store[_ns][key] = std::vector<uint8_t>(p, p + len);
    return len;
}

size_t Preferences::getBytesLength(const char *key) {
    if (!_opened || !key) return 0;
    std::lock_guard<std::mutex> lk(g_prefs_mtx);
    auto ns_it = g_prefs_store.find(_ns);
    if (ns_it == g_prefs_store.end()) return 0;
    auto it = ns_it->second.find(key);
    return it == ns_it->second.end() ? 0 : it->second.size();
}

size_t Preferences::getBytes(const char *key, void *buf, size_t maxLen) {
    if (!_opened || !key || !buf) return 0;
    std::lock_guard<std::mutex> lk(g_prefs_mtx);
    auto ns_it = g_prefs_store.find(_ns);
    if (ns_it == g_prefs_store.end()) return 0;
    auto it = ns_it->second.find(key);
    if (it == ns_it->second.end() || it->second.size() > maxLen) return 0;
    memcpy(buf, it->second.data(), it->second.size());
    return it->second.size();
}

size_t Preferences::putChar(const char *k, int8_t v) { return putBytes(k, &v, sizeof(v)); }
size_t Preferences::putUChar(const char *k, uint8_t v) { return putBytes(k, &v, sizeof(v)); }
size_t Preferences::putShort(const char *k, int16_t v) { return putBytes(k, &v, sizeof(v)); }
size_t Preferences::putUShort(const char *k, uint16_t v) { return putBytes(k, &v, sizeof(v)); }
size_t Preferences::putInt(const char *k, int32_t v) { return putBytes(k, &v, sizeof(v)); }
size_t Preferences::putUInt(const char *k, uint32_t v) { return putBytes(k, &v, sizeof(v)); }
size_t Preferences::putBool(const char *k, bool v) { uint8_t b = v ? 1 : 0; return putBytes(k, &b, 1); }
size_t Preferences::putFloat(const char *k, float v) { return putBytes(k, &v, sizeof(v)); }
size_t Preferences::putString(const char *k, const char *v) {
    if (!v) v = "";
    return putBytes(k, v, strlen(v) + 1);
}

int8_t Preferences::getChar(const char *k, int8_t d) { int8_t v = d; getBytes(k, &v, sizeof(v)); return v; }
uint8_t Preferences::getUChar(const char *k, uint8_t d) { uint8_t v = d; getBytes(k, &v, sizeof(v)); return v; }
int16_t Preferences::getShort(const char *k, int16_t d) { int16_t v = d; getBytes(k, &v, sizeof(v)); return v; }
uint16_t Preferences::getUShort(const char *k, uint16_t d) { uint16_t v = d; getBytes(k, &v, sizeof(v)); return v; }
int32_t Preferences::getInt(const char *k, int32_t d) { int32_t v = d; getBytes(k, &v, sizeof(v)); return v; }
uint32_t Preferences::getUInt(const char *k, uint32_t d) { uint32_t v = d; getBytes(k, &v, sizeof(v)); return v; }
bool Preferences::getBool(const char *k, bool d) {
    uint8_t b = d ? 1 : 0;
    return getBytes(k, &b, 1) == 1 ? (b != 0) : d;
}
float Preferences::getFloat(const char *k, float d) { float v = d; getBytes(k, &v, sizeof(v)); return v; }
String Preferences::getString(const char *k, const String &d) {
    size_t len = getBytesLength(k);
    if (len == 0) return d;
    std::vector<char> buf(len + 1, 0);
    getBytes(k, buf.data(), len);
    return String(buf.data());
}

/* ---------------- sd_diskio2.h Native Parity ---------------- */

namespace {
bool g_native_pdrv_open[2] = {false, false};

fs_std::path ensure_native_raw_bin(const char *dir, bool create_if_missing) {
    if (!dir || !dir[0]) return {};
    fs_std::path p = fs_std::path(dir) / ".raw_sd_card.bin";
    std::error_code ec;
    if (!fs_std::exists(p, ec) && create_if_missing) {
        int fd = ::open(p.c_str(), O_CREAT | O_RDWR, 0644);
        if (fd >= 0) {
            (void)::ftruncate(fd, 16 * 1024 * 1024);
            ::close(fd);
        }
    }
    return p;
}
} // namespace

uint8_t sdcard_init(uint8_t cs, SPIClass *spi, int hz) {
    (void)cs; (void)spi; (void)hz;
    for (uint8_t i = 0; i < 2; ++i) {
        if (!g_native_pdrv_open[i]) {
            g_native_pdrv_open[i] = true;
            return i;
        }
    }
    return 0xFF;
}

uint8_t sdcard_uninit(uint8_t pdrv) {
    if (pdrv < 2) g_native_pdrv_open[pdrv] = false;
    return 0;
}

sdcard_type_t sdcard_type(uint8_t pdrv) {
    const char *dir = native_hal_get_sd_dir();
    if (pdrv >= 2 || !g_native_pdrv_open[pdrv] || !dir || !dir[0]) return CARD_NONE;
    return CARD_SDHC;
}

uint32_t sdcard_num_sectors(uint8_t pdrv) {
    const char *dir = native_hal_get_sd_dir();
    if (pdrv >= 2 || !g_native_pdrv_open[pdrv] || !dir || !dir[0]) return 0;
    return fs::read_native_sd_total_sectors(dir);
}

uint32_t sdcard_sector_size(uint8_t pdrv) {
    (void)pdrv;
    return 512;
}

bool sd_probe_raw(uint8_t pdrv, sdcard_type_t *out_type, uint32_t *out_sectors) {
    const char *dir = native_hal_get_sd_dir();
    if (pdrv >= 2 || !g_native_pdrv_open[pdrv] || !dir || !dir[0]) return false;
    if (out_type) *out_type = CARD_SDHC;
    if (out_sectors) *out_sectors = fs::read_native_sd_total_sectors(dir);
    return true;
}

bool sd_read_sectors_raw(uint8_t pdrv, uint8_t *buffer, uint32_t sector, uint32_t count) {
    const char *dir = native_hal_get_sd_dir();
    if (pdrv >= 2 || !g_native_pdrv_open[pdrv] || !dir || !dir[0] || !buffer || count == 0) return false;
    uint32_t total = fs::read_native_sd_total_sectors(dir);
    if ((uint64_t)sector + (uint64_t)count > (uint64_t)total) return false;

    memset(buffer, 0, (size_t)count * 512U);
    fs_std::path raw_bin = fs_std::path(dir) / ".raw_sd_card.bin";
    std::error_code ec;
    if (!fs_std::exists(raw_bin, ec)) {
        // Synthesize standard FAT32 MBR signature when mounted host dir has no raw header image
        if (sector == 0) {
            buffer[446 + 4] = 0x0C;
            buffer[446 + 8] = 0x00;
            buffer[446 + 9] = 0x08; // LBA 2048
            buffer[510] = 0x55;
            buffer[511] = 0xAA;
        } else if (sector == 2048) {
            memcpy(buffer + 82, "FAT32   ", 8);
            buffer[510] = 0x55;
            buffer[511] = 0xAA;
        }
        return true;
    }

    uint64_t fsz = fs_std::file_size(raw_bin, ec);
    uint64_t off = (uint64_t)sector * 512ULL;
    if (off >= fsz) return true;
    size_t to_read = (size_t)std::min<uint64_t>((uint64_t)count * 512ULL, fsz - off);
    int fd = ::open(raw_bin.c_str(), O_RDONLY);
    if (fd < 0) return false;
    ssize_t r = ::pread(fd, buffer, to_read, (off_t)off);
    ::close(fd);
    return r >= 0;
}

bool sd_write_sectors_raw(uint8_t pdrv, const uint8_t *buffer, uint32_t sector, uint32_t count) {
    const char *dir = native_hal_get_sd_dir();
    if (pdrv >= 2 || !g_native_pdrv_open[pdrv] || !dir || !dir[0] || !buffer || count == 0) return false;
    uint32_t total = fs::read_native_sd_total_sectors(dir);
    if ((uint64_t)sector + (uint64_t)count > (uint64_t)total) return false;

    fs_std::path raw_bin = ensure_native_raw_bin(dir, true);
    std::error_code ec;
    uint64_t fsz = fs_std::file_size(raw_bin, ec);
    uint64_t off = (uint64_t)sector * 512ULL;
    if (off < fsz) {
        size_t to_write = (size_t)std::min<uint64_t>((uint64_t)count * 512ULL, fsz - off);
        int fd = ::open(raw_bin.c_str(), O_RDWR);
        if (fd < 0) return false;
        ssize_t w = ::pwrite(fd, buffer, to_write, (off_t)off);
        ::close(fd);
        if (w != (ssize_t)to_write) return false;
    }

    // Writing a fresh MBR at LBA 0 formats the volume: clear existing user files in host dir
    if (sector == 0) {
        for (const auto &entry : fs_std::directory_iterator(dir, ec)) {
            std::string fn = entry.path().filename().string();
            if (fn == ".raw_sd_card.bin" || fn == ".raw_sd_sectors") continue;
            fs_std::remove_all(entry.path(), ec);
        }
    }
    return true;
}

bool sd_read_raw(uint8_t pdrv, uint8_t *buffer, uint32_t sector) {
    return sd_read_sectors_raw(pdrv, buffer, sector, 1);
}

bool sd_write_raw(uint8_t pdrv, uint8_t *buffer, uint32_t sector) {
    return sd_write_sectors_raw(pdrv, buffer, sector, 1);
}
