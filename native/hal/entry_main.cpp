#include "Arduino.h"
#include "native_hal.h"

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>

extern void setup();
extern void loop();

static volatile sig_atomic_t g_stop_requested = 0;

static void handle_term_sig(int) {
    g_stop_requested = 1;
}

static void arduino_main_loop_task(void *) {
    setup();
    while (!g_stop_requested) {
        loop();
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    vTaskDelete(nullptr);
}

int main(int argc, char **argv) {
    const char *shm_path = nullptr;
    const char *sd_dir = nullptr;
    const char *lfs_dir = "/tmp/brucemod-native-lfs";
    bool adv_profile = true;
    size_t heap_limit = 327680;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--shm") == 0 && i + 1 < argc) {
            shm_path = argv[++i];
        } else if (strcmp(argv[i], "--sd-dir") == 0 && i + 1 < argc) {
            sd_dir = argv[++i];
        } else if (strcmp(argv[i], "--no-sd") == 0) {
            sd_dir = nullptr;
        } else if (strcmp(argv[i], "--lfs-dir") == 0 && i + 1 < argc) {
            lfs_dir = argv[++i];
        } else if (strcmp(argv[i], "--profile") == 0 && i + 1 < argc) {
            const char *p = argv[++i];
            adv_profile = (strcmp(p, "std") != 0);
        } else if (strcmp(argv[i], "--heap-limit") == 0 && i + 1 < argc) {
            heap_limit = (size_t)strtoull(argv[++i], nullptr, 10);
        }
    }

    std::signal(SIGTERM, handle_term_sig);
    std::signal(SIGINT, handle_term_sig);

    if (!native_hal_init(shm_path, sd_dir, lfs_dir, adv_profile, heap_limit)) {
        fprintf(stderr, "FATAL: native_hal_init failed (shm=%s)\n", shm_path ? shm_path : "(null)");
        return 2;
    }

    TaskHandle_t loop_handle = nullptr;
    xTaskCreatePinnedToCore(arduino_main_loop_task, "loopTask", 16384, nullptr, 2, &loop_handle, 1);

    while (!g_stop_requested) {
        native_hal_poll_shm_inputs();
        usleep(2000);
    }

    native_hal_shutdown();
    return 0;
}
