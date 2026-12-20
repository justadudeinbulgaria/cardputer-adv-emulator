cmake_minimum_required(VERSION 3.20)
project(brucemod_cardputer_native LANGUAGES C CXX)

set(CMAKE_C_STANDARD 17)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(BRUCEMOD_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" ON)

set(SAN_FLAGS "")
if(BRUCEMOD_ENABLE_SANITIZERS)
    list(APPEND SAN_FLAGS -fsanitize=address,undefined -fno-omit-frame-pointer)
endif()

find_path(OPENSSL_INCLUDE_DIR openssl/evp.h HINTS /opt/homebrew/opt/openssl@3/include /opt/homebrew/include)
find_library(OPENSSL_CRYPTO_LIB crypto HINTS /opt/homebrew/opt/openssl@3/lib /opt/homebrew/lib REQUIRED)

set(EMU_COMMON_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../common")
if(DEFINED ENV{BRUCEMOD_FIRMWARE_DIR} AND NOT DEFINED BRUCEMOD_FIRMWARE_DIR)
    set(DEFAULT_FW_DIR "$ENV{BRUCEMOD_FIRMWARE_DIR}")
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../../brucemod-alpha-main/platformio.ini")
    set(DEFAULT_FW_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../brucemod-alpha-main")
else()
    set(DEFAULT_FW_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../brucemod-cardputer-adv")
endif()
set(BRUCEMOD_FIRMWARE_DIR "${DEFAULT_FW_DIR}" CACHE PATH "Path to BruceMod hardware firmware repository")
get_filename_component(REPO_ROOT "${BRUCEMOD_FIRMWARE_DIR}" ABSOLUTE)
set(PIO_LIBDEPS "${REPO_ROOT}/.pio/libdeps/m5stack-cardputer")

add_library(brucemod_common STATIC
    "${EMU_COMMON_DIR}/tca8418_model.c"
    "${EMU_COMMON_DIR}/es8311_model.c"
    "${EMU_COMMON_DIR}/st7789_model.c"
)
target_include_directories(brucemod_common PUBLIC "${EMU_COMMON_DIR}")
target_compile_options(brucemod_common PRIVATE -O1 -g ${SAN_FLAGS})

add_library(brucemod_native_hal STATIC
    hal/arduino_core.cpp
    hal/freertos_shim.cpp
    hal/Wire.cpp
    hal/fs_host.cpp
    hal/tft_espi_fb.cpp
    hal/heap_tracker.cpp
    hal/mbedtls_shim.cpp
    mocks/radio_mocks.cpp
)
target_include_directories(brucemod_native_hal PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/hal"
    "${CMAKE_CURRENT_SOURCE_DIR}/mocks"
    "${OPENSSL_INCLUDE_DIR}"
)
target_link_libraries(brucemod_native_hal PUBLIC
    brucemod_common
    "${OPENSSL_CRYPTO_LIB}"
    pthread
)
target_compile_options(brucemod_native_hal PUBLIC -O1 -g -funsigned-char ${SAN_FLAGS} -Wno-unused-parameter)
target_link_options(brucemod_native_hal PUBLIC ${SAN_FLAGS})

add_executable(native_hal_tests
    tests/test_native_hal.cpp
    "${REPO_ROOT}/src/brucemod/core/sd_fat32_format.cpp"
)
target_include_directories(native_hal_tests PRIVATE "${REPO_ROOT}/src/brucemod")
target_link_libraries(native_hal_tests PRIVATE brucemod_native_hal)

# ---- 64-bit mquickjs ROM header generation for arm64 host ----
find_program(HOST_PYTHON3 NAMES python3 REQUIRED)
set(MQJS_DIR "${PIO_LIBDEPS}/mquickjs")
set(MQJS64_DIR "${CMAKE_CURRENT_BINARY_DIR}/mqjs64")
if(EXISTS "${MQJS_DIR}/mquickjs_build.c")
    add_executable(mqjs_stdlib_gen64
        "${REPO_ROOT}/src/brucemod/modules/bjs_interpreter/mqjs_stdlib.c"
        "${MQJS_DIR}/mquickjs_build.c"
    )
    target_include_directories(mqjs_stdlib_gen64 PRIVATE "${MQJS_DIR}")
    target_compile_options(mqjs_stdlib_gen64 PRIVATE -O2 -Wno-unused-parameter)

    add_custom_command(
        OUTPUT "${MQJS64_DIR}/mqjs_stdlib.h" "${MQJS64_DIR}/mquickjs_atom.h" "${MQJS64_DIR}/interpreter64.cpp"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${MQJS64_DIR}"
        COMMAND ${CMAKE_COMMAND} -E copy "${REPO_ROOT}/src/brucemod/modules/bjs_interpreter/interpreter.cpp" "${MQJS64_DIR}/interpreter64.cpp"
        COMMAND "${HOST_PYTHON3}" -c
            "import subprocess, sys; gen, outdir, bjs = sys.argv[1:4]; incs = ['user_classes_js','audio_js','badusb_js','device_js','display_js','dialog_js','globals_js','gpio_js','i2c_js','ir_js','keyboard_js','math_js','mic_js','notification_js','runtime_js','serial_js','storage_js','subghz_js','wifi_js']; r1 = subprocess.check_output([gen, '-m64'], text=True); open(outdir+'/mqjs_stdlib.h','w').write(''.join(f'#include \"{bjs}/{i}.h\"\\n' for i in incs)+'\\n'+r1); r2 = subprocess.check_output([gen, '-a', '-m64'], text=True); open(outdir+'/mquickjs_atom.h','w').write(r2)"
            "$<TARGET_FILE:mqjs_stdlib_gen64>" "${MQJS64_DIR}" "${REPO_ROOT}/src/brucemod/modules/bjs_interpreter"
        DEPENDS mqjs_stdlib_gen64 "${REPO_ROOT}/src/brucemod/modules/bjs_interpreter/mqjs_stdlib.c" "${REPO_ROOT}/src/brucemod/modules/bjs_interpreter/interpreter.cpp"
        VERBATIM
    )
    add_custom_target(gen_mqjs64 DEPENDS "${MQJS64_DIR}/mqjs_stdlib.h" "${MQJS64_DIR}/mquickjs_atom.h" "${MQJS64_DIR}/interpreter64.cpp")
endif()

# ---- Full BruceMod Cardputer ADV Native Firmware Target ----
if(EXISTS "${PIO_LIBDEPS}/ArduinoJson")
    file(GLOB_RECURSE FW_CORE_SRCS CONFIGURE_DEPENDS "${REPO_ROOT}/src/brucemod/core/*.cpp")
    file(GLOB_RECURSE FW_BADUSB_SRCS CONFIGURE_DEPENDS "${REPO_ROOT}/src/brucemod/modules/badusb_ble/*.cpp")
    file(GLOB_RECURSE FW_BJS_SRCS CONFIGURE_DEPENDS "${REPO_ROOT}/src/brucemod/modules/bjs_interpreter/*.cpp")
    list(FILTER FW_BJS_SRCS EXCLUDE REGEX ".*/interpreter\\.cpp$")
    list(APPEND FW_BJS_SRCS "${MQJS64_DIR}/interpreter64.cpp")
    file(GLOB_RECURSE FW_BLE_SRCS CONFIGURE_DEPENDS
        "${REPO_ROOT}/src/brucemod/modules/ble/*.cpp"
        "${REPO_ROOT}/src/brucemod/modules/ble_api/*.cpp"
    )
    file(GLOB_RECURSE FW_GPS_SRCS CONFIGURE_DEPENDS "${REPO_ROOT}/src/brucemod/modules/gps/*.cpp")
    file(GLOB_RECURSE FW_IR_SRCS CONFIGURE_DEPENDS "${REPO_ROOT}/src/brucemod/modules/ir/*.cpp")
    file(GLOB_RECURSE FW_NRF_SRCS CONFIGURE_DEPENDS "${REPO_ROOT}/src/brucemod/modules/NRF24/*.cpp")
    file(GLOB_RECURSE FW_OTHERS_SRCS CONFIGURE_DEPENDS "${REPO_ROOT}/src/brucemod/modules/others/*.cpp")
    file(GLOB_RECURSE FW_PWNA_SRCS CONFIGURE_DEPENDS "${REPO_ROOT}/src/brucemod/modules/pwnagotchi/*.cpp")
    file(GLOB_RECURSE FW_REVSHELL_SRCS CONFIGURE_DEPENDS "${REPO_ROOT}/src/brucemod/modules/reverseShell/*.cpp")
    file(GLOB_RECURSE FW_RF_SRCS CONFIGURE_DEPENDS "${REPO_ROOT}/src/brucemod/modules/rf/*.cpp")
    file(GLOB_RECURSE FW_WIFI_SRCS CONFIGURE_DEPENDS "${REPO_ROOT}/src/brucemod/modules/wifi/*.cpp")

    file(GLOB PORTABLE_LIB_SRCS CONFIGURE_DEPENDS
        "${REPO_ROOT}/lib/HAL/display/tftespi.cpp"
        "${REPO_ROOT}/lib/HAL/io_expander/*.cpp"
        "${REPO_ROOT}/lib/utility/Keyboard.cpp"
        "${REPO_ROOT}/lib/TFT_eSPI_QRcode/src/*.cpp"
        "${REPO_ROOT}/lib/TFT_eSPI_QRcode/src/*.c"
        "${REPO_ROOT}/lib/Bad_Usb_Lib/CH9329_Keyboard.cpp"
        "${REPO_ROOT}/lib/Bad_Usb_Lib/KeyboardLayout_*.cpp"
        "${PIO_LIBDEPS}/SimpleCLI/src/*.cpp"
        "${PIO_LIBDEPS}/SimpleCLI/src/c/*.c"
        "${PIO_LIBDEPS}/TinyGPSPlus/src/*.cpp"
        "${PIO_LIBDEPS}/PNGdec/src/*.cpp"
        "${PIO_LIBDEPS}/PNGdec/src/*.c"
        "${PIO_LIBDEPS}/AnimatedGIF/src/*.cpp"
        "${PIO_LIBDEPS}/AnimatedGIF/src/*.c"
        "${PIO_LIBDEPS}/JPEGDecoder/src/*.cpp"
        "${PIO_LIBDEPS}/JPEGDecoder/src/*.c"
        "${PIO_LIBDEPS}/FFT/src/*.cpp"
        "${PIO_LIBDEPS}/FFT/src/*.c"
        "${PIO_LIBDEPS}/PubSubClient/src/*.cpp"
        "${PIO_LIBDEPS}/rc-switch/*.cpp"
        "${PIO_LIBDEPS}/SmartRC-CC1101-Driver-Lib/*.cpp"
        "${PIO_LIBDEPS}/RF24/*.cpp"
        "${PIO_LIBDEPS}/BER-TLV/src/*.cpp"
        "${MQJS_DIR}/mquickjs.c"
        "${MQJS_DIR}/cutils.c"
        "${MQJS_DIR}/dtoa.c"
        "${MQJS_DIR}/libm.c"
    )
    list(FILTER PORTABLE_LIB_SRCS EXCLUDE REGEX ".*/BER-TLV/src/tests\\.cpp$")
    # Upstream mquickjs.c uses a hand-rolled `((size_t)&((type *)0)->field)` offsetof macro
    # that trips Clang UBSan null-pointer member-access checks; keep ASan active on mquickjs.c
    # and keep full ASan+UBSan active on 100% of BruceMod firmware code.
    set_source_files_properties("${MQJS_DIR}/mquickjs.c" PROPERTIES COMPILE_OPTIONS "-fno-sanitize=undefined")

    add_executable(brucemod-cardputer-native
        hal/entry_main.cpp
        mocks/external_hat_stubs.cpp
        "${REPO_ROOT}/src/main.cpp"
        "${REPO_ROOT}/boards/m5stack-cardputer/interface.cpp"
        ${FW_CORE_SRCS}
        ${FW_BADUSB_SRCS}
        ${FW_BJS_SRCS}
        ${FW_BLE_SRCS}
        ${FW_GPS_SRCS}
        ${FW_IR_SRCS}
        ${FW_NRF_SRCS}
        ${FW_OTHERS_SRCS}
        ${FW_PWNA_SRCS}
        ${FW_REVSHELL_SRCS}
        ${FW_RF_SRCS}
        ${FW_WIFI_SRCS}
        ${PORTABLE_LIB_SRCS}
    )

    if(TARGET gen_mqjs64)
        add_dependencies(brucemod-cardputer-native gen_mqjs64)
    endif()

    target_include_directories(brucemod-cardputer-native PRIVATE
        "${MQJS64_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/hal"
        "${CMAKE_CURRENT_SOURCE_DIR}/mocks"
        "${REPO_ROOT}/boards/m5stack-cardputer"
        "${REPO_ROOT}/src"
        "${REPO_ROOT}/src/brucemod"
        "${REPO_ROOT}/src/brucemod/include"
        "${REPO_ROOT}/src/brucemod/modules/bjs_interpreter"
        "${REPO_ROOT}/lib/HAL"
        "${REPO_ROOT}/lib/utility"
        "${REPO_ROOT}/lib/TFT_eSPI_QRcode/src"
        "${REPO_ROOT}/lib/Bad_Usb_Lib"
        "${PIO_LIBDEPS}/ArduinoJson/src"
        "${PIO_LIBDEPS}/SimpleCLI/src"
        "${PIO_LIBDEPS}/TinyGPSPlus/src"
        "${PIO_LIBDEPS}/PNGdec/src"
        "${PIO_LIBDEPS}/AnimatedGIF/src"
        "${PIO_LIBDEPS}/JPEGDecoder/src"
        "${PIO_LIBDEPS}/FFT/src"
        "${PIO_LIBDEPS}/PubSubClient/src"
        "${PIO_LIBDEPS}/rc-switch"
        "${PIO_LIBDEPS}/SmartRC-CC1101-Driver-Lib"
        "${PIO_LIBDEPS}/RF24"
        "${PIO_LIBDEPS}/RF24/utility"
        "${PIO_LIBDEPS}/BER-TLV/src"
        "${PIO_LIBDEPS}/ESP PN532Killer/src"
        "${PIO_LIBDEPS}/ESP Amiibolink/src"
        "${PIO_LIBDEPS}/ESP Chameleon Ultra/src"
        "${PIO_LIBDEPS}/ESP PN32BLE/src"
        "${PIO_LIBDEPS}/ESP PN532 UART/src"
        "${PIO_LIBDEPS}/Adafruit PN532"
        "${PIO_LIBDEPS}/Adafruit BusIO"
        "${PIO_LIBDEPS}/RFID_MFRC522v2/src"
        "${REPO_ROOT}/lib/PN532_SRIX"
        "${MQJS_DIR}"
        "${REPO_ROOT}/lib/mquickjs_headers"
    )

    target_compile_definitions(brucemod-cardputer-native PRIVATE
        ESP32=1
        ARDUINO=10812
        ARDUINO_ARCH_ESP32=1
        CONFIG_IDF_TARGET_ESP32S3=1
        ARDUINO_M5STACK_CARDPUTER=1
        CARDPUTER=1
        ARDUINO_USB_CDC_ON_BOOT=1
        ARDUINO_USB_MODE=1
        ARDUINO_RUNNING_CORE=1
        ARDUINO_EVENT_RUNNING_CORE=1
        BRUCE_VERSION="cozycanvas1"
        GIT_COMMIT_HASH="Homebrew"
        EEPROMSIZE=128
        LH=8
        LW=6
        FASTLED_RMT_BUILTIN_DRIVER=1
        CONFIG_ASYNC_TCP_STACK_SIZE=4096
        CONFIG_ASYNC_TCP_RUNNING_CORE=1
        CONFIG_ASYNC_TCP_USE_WDT=0
        CORE_DEBUG_LEVEL=0
        CONFIG_BT_NIMBLE_L2CAP_COC_MAX_NUM=2
        MYNEWT_VAL_BLE_L2CAP_COC_MAX_NUM=2
        MYNEWT_VAL_BLE_L2CAP_SIG_MAX_PROCS=2
        ANALOG_BAT_PIN=10
        TCA8418_INT_PIN=11
        TCA8418_I2C_ADDR=0x34
        TCA8418_SDA_PIN=8
        TCA8418_SCL_PIN=9
        ES8311_CODEC=1
        ES8311_ADDR=0x18
        MIC_SPM1423=1
        PIN_CLK=43
        I2S_SCLK_PIN=43
        I2S_DATA_PIN=46
        PIN_DATA=46
        FM_SI4713=1
        FM_RSTPIN=40
        HAS_RGB_LED=1
        RGB_LED=21
        HAS_NS4168_SPKR=1
        BCLK=41
        WCLK=43
        DOUT=42
        MCLK=43
        USB_as_HID=1
        HAS_BTN=0
        BTN_ALIAS="Ok"
        BTN_PIN=0
        BTN_ACT=LOW
        FP=1
        FM=2
        FG=3
        TXLED=44
        LED_ON=HIGH
        LED_OFF=LOW
        USE_CC1101_VIA_SPI=1
        CC1101_GDO0_PIN=GROVE_SDA
        CC1101_SS_PIN=SPI_SS_PIN
        CC1101_MOSI_PIN=SPI_MOSI_PIN
        CC1101_SCK_PIN=SPI_SCK_PIN
        CC1101_MISO_PIN=SPI_MISO_PIN
        USE_NRF24_VIA_SPI=1
        NRF24_CE_PIN=GROVE_SDA
        NRF24_SS_PIN=SPI_SS_PIN
        NRF24_MOSI_PIN=SPI_MOSI_PIN
        NRF24_SCK_PIN=SPI_SCK_PIN
        NRF24_MISO_PIN=SPI_MISO_PIN
        USE_W5500_VIA_SPI=1
        W5500_SS_PIN=SPI_SS_PIN
        W5500_MOSI_PIN=SPI_MOSI_PIN
        W5500_SCK_PIN=SPI_SCK_PIN
        W5500_MISO_PIN=SPI_MISO_PIN
        W5500_INT_PIN=GROVE_SDA
        LORA_SCK=SPI_SCK_PIN
        LORA_MISO=SPI_MISO_PIN
        LORA_MOSI=SPI_MOSI_PIN
        LORA_CS=5
        LORA_RST=3
        LORA_DIO0=4
        HAS_SCREEN=1
        ROTATION=1
        BACKLIGHT=38
        MINBRIGHT=160
        USER_SETUP_LOADED=1
        USE_HSPI_PORT=1
        ST7789_2_DRIVER=1
        TFT_RGB_ORDER=1
        TFT_WIDTH=135
        TFT_HEIGHT=240
        TFT_BACKLIGHT_ON=1
        TFT_BL=38
        TFT_RST=33
        TFT_DC=34
        TFT_MOSI=35
        TFT_SCLK=36
        TFT_CS=37
        TOUCH_CS=-1
        SMOOTH_FONT=1
        SPI_FREQUENCY=20000000
        SPI_READ_FREQUENCY=20000000
        SPI_TOUCH_FREQUENCY=2500000
        SDCARD_CS=12
        SDCARD_SCK=40
        SDCARD_MISO=39
        SDCARD_MOSI=14
        GROVE_SDA=2
        GROVE_SCL=1
        SPI_SCK_PIN=40
        SPI_MOSI_PIN=14
        SPI_MISO_PIN=39
        SPI_SS_PIN=GROVE_SCL
        DEVICE_NAME="M5Stack Cardputer"
        "IR_TX_PINS={ {\"Default\", TXLED}, {\"M5 IR Mod\", GROVE_SDA}, {\"Grove W\", GROVE_SCL}, {\"Grove Y\", GROVE_SDA}, {\"ADV 3\", 3},{\"ADV 4\", 4},{\"ADV 5\", 5},{\"ADV 6\", 6},{\"ADV 13\", 13},{\"ADV 15\", 15} }"
        "IR_RX_PINS={ {\"M5 IR Mod\", GROVE_SCL}, {\"Grove W\", GROVE_SCL}, {\"Grove Y\", GROVE_SDA},{\"ADV 3\", 3},{\"ADV 4\", 4},{\"ADV 5\", 5},{\"ADV 6\", 6},{\"ADV 13\", 13},{\"ADV 15\", 15} }"
        "RF_TX_PINS={ {\"M5 RF433T\", GROVE_SDA}, {\"Grove W\", GROVE_SCL}, {\"Grove Y\", GROVE_SDA},{\"ADV 3\", 3},{\"ADV 4\", 4},{\"ADV 5\", 5},{\"ADV 6\", 6},{\"ADV 13\", 13},{\"ADV 15\", 15} }"
        "RF_RX_PINS={ {\"M5 RF433R\", GROVE_SCL}, {\"Grove W\", GROVE_SCL}, {\"Grove Y\", GROVE_SDA},{\"ADV 3\", 3},{\"ADV 4\", 4},{\"ADV 5\", 5},{\"ADV 6\", 6},{\"ADV 13\", 13},{\"ADV 15\", 15} }"
    )

    target_compile_options(brucemod-cardputer-native PRIVATE
        -O1 -g -funsigned-char ${SAN_FLAGS}
        -Wno-unused-parameter
        -Wno-unused-variable
        -Wno-narrowing
        -Wno-comment
        -Wno-sign-compare
        -Wno-overloaded-virtual
        -Wno-writable-strings
        -Wno-deprecated-declarations
    )
    target_link_libraries(brucemod-cardputer-native PRIVATE brucemod_native_hal)
endif()
