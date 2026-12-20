#ifndef BRUCEMOD_FS_H
#define BRUCEMOD_FS_H

#include "Arduino.h"
#include <memory>

#define FILE_READ   "r"
#define FILE_WRITE  "w"
#define FILE_APPEND "a"

namespace fs {

enum SeekMode {
    SeekSet = 0,
    SeekCur = 1,
    SeekEnd = 2
};

class FileImpl;
class FSImpl;

class File : public Stream {
private:
    std::shared_ptr<FileImpl> _p;

public:
    File() = default;
    explicit File(std::shared_ptr<FileImpl> p) : _p(std::move(p)) {}

    size_t write(uint8_t b) override;
    size_t write(const uint8_t *buf, size_t size) override;
    int available() override;
    int read() override;
    int peek() override;
    void flush() override;

    size_t read(uint8_t *buf, size_t size);
    size_t readBytes(char *buffer, size_t length) { return read(reinterpret_cast<uint8_t *>(buffer), length); }
    bool seek(uint32_t pos, SeekMode mode = SeekSet);
    size_t position() const;
    size_t size() const;
    void close();
    operator bool() const;
    time_t getLastWrite();
    const char *path() const;
    const char *name() const;
    boolean isDirectory(void);
    File openNextFile(const char *mode = FILE_READ);
    String getNextFileName(void);
    String getNextFileName(bool *isDir);
    void rewindDirectory(void);
};

class FS {
protected:
    std::shared_ptr<FSImpl> _impl;

public:
    FS() = default;
    explicit FS(std::shared_ptr<FSImpl> impl) : _impl(std::move(impl)) {}
    virtual ~FS() = default;

    File open(const char *path, const char *mode = FILE_READ, const bool create = false);
    File open(const String &path, const char *mode = FILE_READ, const bool create = false) {
        return open(path.c_str(), mode, create);
    }
    bool exists(const char *path);
    bool exists(const String &path) { return exists(path.c_str()); }
    bool remove(const char *path);
    bool remove(const String &path) { return remove(path.c_str()); }
    bool rename(const char *pathFrom, const char *pathTo);
    bool rename(const String &pathFrom, const String &pathTo) { return rename(pathFrom.c_str(), pathTo.c_str()); }
    bool mkdir(const char *path);
    bool mkdir(const String &path) { return mkdir(path.c_str()); }
    bool rmdir(const char *path);
    bool rmdir(const String &path) { return rmdir(path.c_str()); }
};

} // namespace fs

using fs::File;
using fs::FS;
using fs::SeekCur;
using fs::SeekEnd;
using fs::SeekMode;
using fs::SeekSet;

#endif /* BRUCEMOD_FS_H */
