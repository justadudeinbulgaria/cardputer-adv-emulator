cmake_minimum_required(VERSION 3.20)
project(brucemod_wasm_preview LANGUAGES C CXX)

set(CMAKE_C_STANDARD 17)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(EMU_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")
set(EMU_COMMON_DIR "${EMU_ROOT}/common")
set(EMU_NATIVE_DIR "${EMU_ROOT}/native")

if(DEFINED ENV{BRUCEMOD_FIRMWARE_DIR} AND NOT DEFINED BRUCEMOD_FIRMWARE_DIR)
    set(DEFAULT_FW_DIR "$ENV{BRUCEMOD_FIRMWARE_DIR}")
elseif(EXISTS "${EMU_ROOT}/../brucemod-alpha-main/platformio.ini")
    set(DEFAULT_FW_DIR "${EMU_ROOT}/../brucemod-alpha-main")
else()
    set(DEFAULT_FW_DIR "${EMU_ROOT}/../brucemod-cardputer-adv")
endif()
set(BRUCEMOD_FIRMWARE_DIR "${DEFAULT_FW_DIR}" CACHE PATH "Path to BruceMod firmware repository")
get_filename_component(REPO_ROOT "${BRUCEMOD_FIRMWARE_DIR}" ABSOLUTE)
set(PIO_LIBDEPS "${REPO_ROOT}/.pio/libdeps/m5stack-cardputer")
set(MQJS_DIR "${PIO_LIBDEPS}/mquickjs")
set(MQJS32_DIR "${CMAKE_CURRENT_BINARY_DIR}/mqjs32")

add_library(brucemod_wasm_common STATIC
    "${EMU_COMMON_DIR}/tca8418_model.c"
    "${EMU_COMMON_DIR}/es8311_model.c"
    "${EMU_COMMON_DIR}/st7789_model.c"
)
target_include_directories(brucemod_wasm_common PUBLIC "${EMU_COMMON_DIR}")
target_compile_options(brucemod_wasm_common PRIVATE -O2)

add_library(brucemod_wasm_hal STATIC
    "${EMU_NATIVE_DIR}/hal/arduino_core.cpp"
    "${EMU_NATIVE_DIR}/hal/Wire.cpp"
    "${EMU_NATIVE_DIR}/hal/fs_host.cpp"
    "${EMU_NATIVE_DIR}/hal/tft_espi_fb.cpp"
    "${EMU_NATIVE_DIR}/hal/heap_tracker.cpp"
    "${EMU_NATIVE_DIR}/mocks/radio_mocks.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/wasm_freertos_fibers.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/wasm_crypto_portable.cpp"
)
target_include_directories(brucemod_wasm_hal PUBLIC
    "${EMU_NATIVE_DIR}/hal"
    "${EMU_NATIVE_DIR}/mocks"
)
target_link_libraries(brucemod_wasm_hal PUBLIC brucemod_wasm_common)
target_compile_options(brucemod_wasm_hal PUBLIC -O2 -funsigned-char -Wno-unused-parameter)

file(GLOB_RECURSE FW_CORE_SRCS CONFIGURE_DEPENDS "${REPO_ROOT}/src/brucemod/core/*.cpp")
file(GLOB_RECURSE FW_BADUSB_SRCS CONFIGURE_DEPENDS "${REPO_ROOT}/src/brucemod/modules/badusb_ble/*.cpp")
file(GLOB_RECURSE FW_BJS_SRCS CONFIGURE_DEPENDS "${REPO_ROOT}/src/brucemod/modules/bjs_interpreter/*.cpp")
list(FILTER FW_BJS_SRCS EXCLUDE REGEX ".*/interpreter\\.cpp$")
list(APPEND FW_BJS_SRCS "${MQJS32_DIR}/interpreter32.cpp")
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

add_executable(brucemod
    "${CMAKE_CURRENT_SOURCE_DIR}/wasm_entry.cpp"
    "${EMU_NATIVE_DIR}/mocks/external_hat_stubs.cpp"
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

target_include_directories(brucemod PRIVATE
    "${MQJS32_DIR}"
    "${EMU_NATIVE_DIR}/hal"
    "${EMU_NATIVE_DIR}/mocks"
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

target_compile_definitions(brucemod PRIVATE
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
    GIT_COMMIT_HASH="WebPreview"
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

target_compile_options(brucemod PRIVATE
    -O2 -funsigned-char
    -include stdlib.h
    -Wno-unused-parameter
    -Wno-unused-variable
    -Wno-narrowing
    -Wno-sign-compare
    -Wno-deprecated-declarations
    -Wno-writable-strings
)

target_link_libraries(brucemod PRIVATE brucemod_wasm_hal)

target_link_options(brucemod PRIVATE
    -O2
    -sASYNCIFY=1
    -sASYNCIFY_STACK_SIZE=65536
    -sALLOW_MEMORY_GROWTH=1
    -sINITIAL_MEMORY=33554432
    -sSTACK_SIZE=262144
    -sFORCE_FILESYSTEM=1
    -sMODULARIZE=1
    -sEXPORT_ES6=1
    -sEXPORT_NAME=createBruceModPreview
    -sENVIRONMENT=web,worker
    "-sEXPORTED_FUNCTIONS=['_emu_wasm_start','_emu_wasm_push_key','_emu_wasm_set_g0','_emu_wasm_serial_write','_emu_wasm_set_battery_mv','_emu_wasm_inject_radio','_malloc','_free']"
    "-sEXPORTED_RUNTIME_METHODS=['ccall','cwrap','UTF8ToString','stringToUTF8','lengthBytesUTF8','FS','HEAPU8','HEAPU16']"
)
