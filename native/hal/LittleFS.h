#ifndef BRUCEMOD_LITTLEFS_H
#define BRUCEMOD_LITTLEFS_H

#include "FS.h"

namespace fs {

class LittleFSFS : public FS {
private:
    bool _mounted = false;

public:
    LittleFSFS();
    bool begin(bool formatOnFail = false, const char *basePath = "/littlefs", uint8_t maxOpenFiles = 10, const char *partitionLabel = "spiffs");
    bool format();
    size_t totalBytes();
    size_t usedBytes();
    void setPartitionSize(size_t sz) { (void)sz; }
    void end();
};

} // namespace fs

extern fs::LittleFSFS LittleFS;

#endif /* BRUCEMOD_LITTLEFS_H */
