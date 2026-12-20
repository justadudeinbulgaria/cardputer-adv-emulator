#include "Arduino.h"
#include "FS.h"
#include "LittleFS.h"
#include "SD.h"
#include "TFT_eSPI.h"
#include "Wire.h"
#include "Adafruit_TCA8418.h"
#include "cardputer_shm.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "heap_tracker.h"
#include "mbedtls/aes.h"
#include "mbedtls/md.h"
#include "mbedtls/sha256.h"
#include "native_hal.h"
#include "core/sd_fat32_format.h"

#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <unistd.h>
#include <vector>

namespace stdfs = std::filesystem;

static volatile bool g_kb_irq_fired = false;
static void test_gpio11_isr(void *arg) {
    bool *flag = static_cast<bool *>(arg);
    if (flag) *flag = true;
    g_kb_irq_fired = true;
}

static void test_wire1_tca8418_triggers_gpio11_isr_and_reads_fifo(const stdfs::path &tmp) {
    stdfs::path shm_p = tmp / "hal1.shm";
    stdfs::path sd_p = tmp / "sd1";
    stdfs::path lfs_p = tmp / "lfs1";
    stdfs::create_directories(sd_p);
    stdfs::create_directories(lfs_p);

    native_hal_init(shm_p.c_str(), sd_p.c_str(), lfs_p.c_str(), /*adv_profile=*/true, 327680);
    CardputerShm *shm = native_hal_get_shm();
    assert(shm != nullptr);

    Wire1.begin(8, 9);
    Adafruit_TCA8418 tca;
    bool ok = tca.begin(0x34, &Wire1);
    assert(ok);

    Wire1.beginTransmission(0x18);
    assert(Wire1.endTransmission() == 0); // ES8311 present on ADV

    tca.matrix(7, 8);
    tca.flush();
    bool arg_flag = false;
    g_kb_irq_fired = false;
    pinMode(11, INPUT);
    attachInterruptArg(digitalPinToInterrupt(11), test_gpio11_isr, &arg_flag, CHANGE);
    tca.enableInterrupts();

    // Push Enter press (raw code 67 => 0x80 | 67 = 0xC3) into shm->key_ring
    uint8_t ev_byte = 0x80u | 67u;
    cardputer_ring_write(
        &shm->key_ring.head, &shm->key_ring.tail, shm->key_ring.data, CARDPUTER_KEY_RING_SIZE, &ev_byte, 1
    );
    native_hal_poll_shm_inputs();

    assert(g_kb_irq_fired);
    assert(arg_flag);
    assert(digitalRead(11) == LOW);
    assert(tca.available() == 1);

    int kev = tca.getEvent();
    assert((kev & 0x80) != 0);
    assert((kev & 0x7F) == 67);

    tca.writeRegister(TCA8418_REG_INT_STAT, 1);
    int istat = tca.readRegister(TCA8418_REG_INT_STAT);
    assert((istat & 0x01) == 0);
    assert(digitalRead(11) == HIGH);

    native_hal_shutdown();
}

static void test_std_profile_74hc138_gpio_matrix_fallback(const stdfs::path &tmp) {
    stdfs::path shm_p = tmp / "hal_std.shm";
    stdfs::path lfs_p = tmp / "lfs_std";
    stdfs::create_directories(lfs_p);

    native_hal_init(shm_p.c_str(), nullptr, lfs_p.c_str(), /*adv_profile=*/false, 327680);
    CardputerShm *shm = native_hal_get_shm();

    Wire1.begin(8, 9);
    Adafruit_TCA8418 tca;
    assert(!tca.begin(0x34, &Wire1)); // Not present in std profile!

    // Configure 74HC138 output pins {8,9,11} and input pins {13,15,3,4,5,6,7}
    const int outs[3] = {8, 9, 11};
    const int ins[7] = {13, 15, 3, 4, 5, 6, 7};
    for (int p : outs) pinMode(p, OUTPUT);
    for (int p : ins) pinMode(p, INPUT_PULLUP);

    // Push Enter (row=2, col=13 => raw=67) press into shm->key_ring
    uint8_t ev_press = 0x80u | 67u;
    cardputer_ring_write(
        &shm->key_ring.head, &shm->key_ring.tail, shm->key_ring.data, CARDPUTER_KEY_RING_SIZE, &ev_press, 1
    );
    native_hal_poll_shm_inputs();

    // Scan 8 address combinations like lib/utility/Keyboard.cpp:
    // col=13 is X_map_chart[6] (input pin ins[6]=7) on odd side, row=2 -> y decoder state
    int detected_low_count = 0;
    for (int y = 0; y < 8; ++y) {
        digitalWrite(8, (y & 1) ? HIGH : LOW);
        digitalWrite(9, (y & 2) ? HIGH : LOW);
        digitalWrite(11, (y & 4) ? HIGH : LOW);
        for (int i = 0; i < 7; ++i) {
            if (digitalRead(ins[i]) == LOW) detected_low_count++;
        }
    }
    assert(detected_low_count == 1);

    uint8_t ev_rel = 67u;
    cardputer_ring_write(
        &shm->key_ring.head, &shm->key_ring.tail, shm->key_ring.data, CARDPUTER_KEY_RING_SIZE, &ev_rel, 1
    );
    native_hal_poll_shm_inputs();

    detected_low_count = 0;
    for (int y = 0; y < 8; ++y) {
        digitalWrite(8, (y & 1) ? HIGH : LOW);
        digitalWrite(9, (y & 2) ? HIGH : LOW);
        digitalWrite(11, (y & 4) ? HIGH : LOW);
        for (int i = 0; i < 7; ++i) {
            if (digitalRead(ins[i]) == LOW) detected_low_count++;
        }
    }
    assert(detected_low_count == 0);
    native_hal_shutdown();
}

static std::atomic<bool> g_worker_stop{false};
static std::atomic<int> g_worker_iters{0};

static void alloc_worker_task(void *param) {
    (void)param;
    while (!g_worker_stop.load()) {
        String s = "BruceModHeapStress_";
        for (int i = 0; i < 8; ++i) { s += String(i); }
        g_worker_iters.fetch_add(1);
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    vTaskDelete(nullptr);
}

static void test_freertos_suspend_resume_under_heavy_alloc_no_deadlock(const stdfs::path &tmp) {
    stdfs::path shm_p = tmp / "hal2.shm";
    stdfs::path lfs_p = tmp / "lfs2";
    stdfs::create_directories(lfs_p);
    native_hal_init(shm_p.c_str(), nullptr, lfs_p.c_str(), true, 327680);

    g_worker_stop.store(false);
    g_worker_iters.store(0);
    TaskHandle_t h = nullptr;
    BaseType_t rc = xTaskCreate(alloc_worker_task, "worker", 4096, nullptr, 2, &h);
    assert(rc == pdPASS && h != nullptr);

    while (g_worker_iters.load() < 5) { usleep(1000); }

    for (int i = 0; i < 250; ++i) {
        vTaskSuspend(h);
        String main_alloc = "MainThreadSafeWhileSuspended_" + String(i);
        assert(main_alloc.length() > 10);
        vTaskResume(h);
        if ((i % 25) == 0) usleep(1000);
    }

    g_worker_stop.store(true);
    usleep(20000);
    native_hal_shutdown();
}

static void test_tft_espi_sprite_push_and_text_log(const stdfs::path &tmp) {
    stdfs::path shm_p = tmp / "hal3.shm";
    stdfs::path lfs_p = tmp / "lfs3";
    stdfs::create_directories(lfs_p);
    native_hal_init(shm_p.c_str(), nullptr, lfs_p.c_str(), true, 327680);
    CardputerShm *shm = native_hal_get_shm();

    TFT_eSPI tft(135, 240);
    tft.init();
    tft.setRotation(1);
    assert(tft.width() == 240 && tft.height() == 135);
    tft.fillScreen(TFT_BLACK);
    tft.setTextColor(TFT_GREEN, TFT_BLACK);
    tft.drawCentreString("BruceMod", 120, 10, 1);

    TFT_eSprite spr(&tft);
    void *buf = spr.createSprite(40, 20);
    assert(buf != nullptr);
    spr.fillSprite(TFT_RED);
    spr.pushSprite(5, 5);
    spr.deleteSprite();

    assert(shm->fb_rgb565[6 * 240 + 6] == TFT_RED);
    bool has_green_glyph = false;
    for (size_t i = 0; i < CARDPUTER_FB_PIXELS; ++i) {
        if (shm->fb_rgb565[i] == TFT_GREEN) {
            has_green_glyph = true;
            break;
        }
    }
    assert(has_green_glyph);

    char text_out[512] = {0};
    uint32_t n = cardputer_ring_read(
        &shm->text_ring.head,
        &shm->text_ring.tail,
        shm->text_ring.data,
        CARDPUTER_TEXT_RING_SIZE,
        reinterpret_cast<uint8_t *>(text_out),
        sizeof(text_out) - 1
    );
    assert(n > 0);
    assert(std::string(text_out, n).find("BruceMod") != std::string::npos);

    native_hal_shutdown();
}

static void test_sd_and_littlefs_mount_and_crypto(const stdfs::path &tmp) {
    stdfs::path shm_p = tmp / "hal4.shm";
    stdfs::path lfs_p = tmp / "lfs4";
    stdfs::create_directories(lfs_p);

    // First verify --no-sd (sd_dir == nullptr) reports cardSize() == 0
    native_hal_init(shm_p.c_str(), nullptr, lfs_p.c_str(), true, 327680);
    assert(LittleFS.begin(true));
    assert(!SD.begin(12));
    assert(SD.cardSize() == 0);
    native_hal_shutdown();

    // Now with mounted SD directory
    stdfs::path sd_p = tmp / "sd4";
    stdfs::create_directories(sd_p);
    native_hal_init(shm_p.c_str(), sd_p.c_str(), lfs_p.c_str(), true, 327680);
    assert(SD.begin(12));
    assert(SD.cardSize() > 0);
    assert(SD.mkdir("/bruce"));
    File f = SD.open("/bruce/test.txt", FILE_WRITE);
    assert((bool)f);
    f.print("hello_adv");
    f.close();

    File r = SD.open("/bruce/test.txt", FILE_READ);
    assert((bool)r);
    assert(r.readString() == "hello_adv");
    r.close();

    // Verify mbedtls AES-256-CBC roundtrip (used by Authenticator vault)
    uint8_t key[32] = {1, 2, 3, 4, 5};
    uint8_t iv_enc[16] = {9, 8, 7, 6};
    uint8_t iv_dec[16] = {9, 8, 7, 6};
    uint8_t plain[32] = "BruceModAuthVaultSecret12345678";
    uint8_t cipher[32] = {0};
    uint8_t out[32] = {0};

    mbedtls_aes_context aes;
    mbedtls_aes_init(&aes);
    assert(mbedtls_aes_setkey_enc(&aes, key, 256) == 0);
    assert(mbedtls_aes_crypt_cbc(&aes, MBEDTLS_AES_ENCRYPT, 32, iv_enc, plain, cipher) == 0);
    assert(memcmp(plain, cipher, 32) != 0);
    assert(mbedtls_aes_setkey_dec(&aes, key, 256) == 0);
    assert(mbedtls_aes_crypt_cbc(&aes, MBEDTLS_AES_DECRYPT, 32, iv_dec, cipher, out) == 0);
    assert(memcmp(plain, out, 32) == 0);
    mbedtls_aes_free(&aes);

    native_hal_shutdown();
}

static void test_fat32_layout_sniffer_and_block_formatter_up_to_2tb() {
    SdFat32Layout l64m{}, l32g{}, l64g{}, l128g{}, l512g{}, l2tb{};
    assert(sdComputeFat32Layout((64ULL * 1024 * 1024) / 512, &l64m));
    assert(l64m.partStart == 2048 && l64m.secPerClus == 1 && l64m.totalClusters >= 65526);

    assert(sdComputeFat32Layout((uint32_t)((32ULL * 1024 * 1024 * 1024) / 512), &l32g));
    assert(l32g.partStart == 8192 && l32g.secPerClus == 64 && l32g.totalClusters >= 65526);

    assert(sdComputeFat32Layout((uint32_t)((64ULL * 1024 * 1024 * 1024) / 512), &l64g));
    assert(l64g.partStart == 8192 && l64g.secPerClus == 64 && l64g.totalClusters > 2000000);
    assert((l64g.dataStartLba - l64g.partStart) % l64g.secPerClus == 0);

    assert(sdComputeFat32Layout((uint32_t)((128ULL * 1024 * 1024 * 1024) / 512), &l128g));
    assert(l128g.partStart == 8192 && l128g.secPerClus == 64 && l128g.totalClusters > 4000000);

    assert(sdComputeFat32Layout((uint32_t)((512ULL * 1024 * 1024 * 1024) / 512), &l512g));
    assert(l512g.partStart == 8192 && l512g.secPerClus == 128 && l512g.totalClusters > 8000000);

    assert(sdComputeFat32Layout(0xFFFFFFFFU, &l2tb));
    assert(l2tb.partStart == 8192 && l2tb.secPerClus == 128 && l2tb.totalClusters <= 0x0FFFFFF0U);

    assert(strcmp(sdCardClassName(false, 1ULL << 30), "SDSC") == 0);
    assert(strcmp(sdCardClassName(true, 16ULL << 30), "SDHC") == 0);
    assert(strcmp(sdCardClassName(true, 64ULL << 30), "SDXC") == 0);

    uint8_t s0[512] = {0};
    uint8_t s1[512] = {0};
    assert(strcmp(sdDetectRawFsLabel(s0, nullptr, nullptr), "Blank/RAW") == 0);
    memcpy(s0 + 3, "EXFAT   ", 8);
    assert(strcmp(sdDetectRawFsLabel(s0, nullptr, nullptr), "exFAT") == 0);
    memset(s0, 0, sizeof(s0));
    s0[446 + 4] = 0xEE;
    s0[510] = 0x55; s0[511] = 0xAA;
    memcpy(s1, "EFI PART", 8);
    assert(strcmp(sdDetectRawFsLabel(s0, s1, nullptr), "GPT") == 0);

    struct SparseDisk {
        std::map<uint32_t, std::vector<uint8_t>> sectors;
        uint8_t lastPct = 0;
    } disk;
    disk.sectors[1] = std::vector<uint8_t>(512, 0xAA);

    auto writer = [](void *ctx, uint32_t lba, const uint8_t *buf, uint32_t count) -> bool {
        auto *d = static_cast<SparseDisk *>(ctx);
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t cur = lba + i;
            if (cur < 40 || (cur >= 8192 && cur < 8260)) {
                d->sectors[cur].assign(buf + i * 512, buf + (i + 1) * 512);
            }
        }
        return true;
    };
    auto prog = [](void *ctx, uint8_t pct) {
        auto *d = static_cast<SparseDisk *>(ctx);
        assert(pct >= d->lastPct);
        d->lastPct = pct;
    };

    SdFat32Layout outLay{};
    uint32_t sec64g = (uint32_t)((64ULL * 1024 * 1024 * 1024) / 512);
    assert(sdFormatFat32Blocks(sec64g, "bruce64", writer, &disk, prog, &disk, &outLay));
    assert(disk.lastPct == 100);
    assert(disk.sectors[0][446 + 4] == 0x0C);
    assert(disk.sectors[1] == std::vector<uint8_t>(512, 0x00));
    assert(memcmp(disk.sectors[8192].data() + 71, "BRUCE64    ", 11) == 0);
    assert(memcmp(disk.sectors[8192].data() + 82, "FAT32   ", 8) == 0);
    assert(disk.sectors[8192][13] == 64);
}

int main() {
    char tmpl[] = "/tmp/cpemu-hal-test-XXXXXX";
    char *dir = mkdtemp(tmpl);
    assert(dir != nullptr);
    stdfs::path tmp(dir);

    test_wire1_tca8418_triggers_gpio11_isr_and_reads_fifo(tmp);
    test_std_profile_74hc138_gpio_matrix_fallback(tmp);
    test_freertos_suspend_resume_under_heavy_alloc_no_deadlock(tmp);
    test_tft_espi_sprite_push_and_text_log(tmp);
    test_sd_and_littlefs_mount_and_crypto(tmp);
    test_fat32_layout_sniffer_and_block_formatter_up_to_2tb();

    stdfs::remove_all(tmp);
    printf("ALL NATIVE HAL TESTS PASSED\n");
    return 0;
}
