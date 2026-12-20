#ifndef BRUCEMOD_SD_H
#define BRUCEMOD_SD_H

#include "FS.h"
#include "SPI.h"

#ifndef _SD_DEFINES_H_
#define _SD_DEFINES_H_
typedef enum {
    CARD_NONE = 0,
    CARD_MMC = 1,
    CARD_SD = 2,
    CARD_SDHC = 3,
    CARD_UNKNOWN = 4
} sdcard_type_t;
#endif

namespace fs {

class SDFS : public FS {
private:
    bool _mounted = false;

public:
    SDFS();
    bool begin(uint8_t ssPin = 12, SPIClass &spi = SPI, uint32_t frequency = 4000000, const char *mountpoint = "/sd", uint8_t max_files = 5, bool format_if_empty = false);
    void end();
    sdcard_type_t cardType();
    uint64_t cardSize();
    uint64_t totalBytes();
    uint64_t usedBytes();
    uint32_t numSectors() { return (uint32_t)(cardSize() / 512ULL); }
    uint32_t sectorSize() { return 512; }
    bool readRAW(uint8_t *buffer, uint32_t sector);
    bool writeRAW(uint8_t *buffer, uint32_t sector);
};

} // namespace fs

extern fs::SDFS SD;

#endif /* BRUCEMOD_SD_H */
