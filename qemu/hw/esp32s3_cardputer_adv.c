/*
 * M5Stack Cardputer ADV / Standard Board Peripherals for Espressif QEMU esp32s3
 *
 * Attaches CardputerShm (CARDPUTER_SHM_PATH) and shared hardware models
 * (tca8418_model, es8311_model, st7789_model) to Esp32s3SocState so unmodified
 * ESP32-S3 Cardputer firmware binaries boot cleanly with real ST7789 SPI3 display,
 * TCA8418 (0x34) + GPIO 11 ISR keypad, ES8311 (0x18) audio codec, 74HC138 Std
 * matrix fallback, ssi-sd SPI2 MicroSD, USB-Serial-JTAG CDC, GPS UART RX,
 * calibrated ADC1 battery sensing, and 0x600DF000 virtual radio/trace MMIO bridge.
 */

#include "qemu/osdep.h"
#include "qemu/log.h"
#include "qemu/error-report.h"
#include "qemu/timer.h"
#include "qapi/error.h"
#include "hw/hw.h"
#include "hw/irq.h"
#include "hw/sysbus.h"
#include "hw/ssi/ssi.h"
#include "hw/sd/sd.h"
#include "hw/qdev-properties.h"
#include "sysemu/blockdev.h"
#include "sysemu/block-backend.h"
#include "chardev/char-fe.h"

#include "hw/misc/esp32s3_reg.h"
#include "hw/xtensa/esp32s3_intc.h"
#include "hw/dma/esp_gdma.h"
#include "hw/char/esp32_uart.h"
#include "hw/nvram/esp_efuse.h"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#include "cardputer_shm.h"
#include "tca8418_model.h"
#include "es8311_model.h"
#include "st7789_model.h"

/* ESP32-S3 GPIO Matrix Signal Indices (from soc/gpio_sig_map.h) */
#define S3_SIG_U1RXD_IN          15
#define S3_SIG_U2RXD_IN          18
#define S3_SIG_SPI3_CLK_OUT      66
#define S3_SIG_SPI3_Q_OUT        67
#define S3_SIG_SPI3_D_OUT        68
#define S3_SIG_SPI3_CS0_OUT      71
#define S3_SIG_I2CEXT0_SCL_IN    89
#define S3_SIG_I2CEXT0_SDA_IN    90
#define S3_SIG_I2CEXT1_SCL_IN    91
#define S3_SIG_I2CEXT1_SDA_IN    92
#define S3_SIG_FSPICLK_OUT      101
#define S3_SIG_FSPIQ_OUT        102
#define S3_SIG_FSPID_OUT        103
#define S3_SIG_FSPICS0_OUT      110

/* ESP32-S3 I2C opcodes (from hal/esp32s3/include/hal/i2c_ll.h) */
#define S3_I2C_CMD_WRITE    1
#define S3_I2C_CMD_STOP     2
#define S3_I2C_CMD_READ     3
#define S3_I2C_CMD_END      4
#define S3_I2C_CMD_RESTART  6

/* ESP32-S3 I2C interrupt bits */
#define S3_I2C_INT_RXFIFO_WM      BIT(0)
#define S3_I2C_INT_TXFIFO_WM      BIT(1)
#define S3_I2C_INT_END_DETECT     BIT(3)
#define S3_I2C_INT_BYTE_DONE      BIT(4)
#define S3_I2C_INT_TRANS_COMPLETE BIT(7)
#define S3_I2C_INT_TIME_OUT       BIT(8)
#define S3_I2C_INT_TRANS_START    BIT(9)
#define S3_I2C_INT_NACK           BIT(10)

/* Virtual MMIO Bridge at 0x600DF000 (for opt-in m5stack-cardputer-qemu env) */
#define CARDPUTER_BRIDGE_BASE     0x600DF000u
#define CARDPUTER_BRIDGE_MAGIC    0x43504252u /* 'CPBR' */

#define CP_NUM_GPIOS 54

typedef struct CardputerAdvState CardputerAdvState;

typedef struct CpSpiCtrl {
    CardputerAdvState *parent;
    int host_idx; /* 2 = GPSPI2 (FSPI), 3 = GPSPI3 (HSPI) */
    GdmaPeripheral gdma_periph;
    MemoryRegion mr;
    qemu_irq irq;
    qemu_irq dma_irq;

    uint32_t cmd;
    uint32_t addr;
    uint32_t ctrl;
    uint32_t clock;
    uint32_t user;
    uint32_t user1;
    uint32_t user2;
    uint32_t ms_dlen;
    uint32_t misc;
    uint32_t din_mode;
    uint32_t din_num;
    uint32_t dout_mode;
    uint32_t dma_conf;
    uint32_t dma_int_ena;
    uint32_t dma_int_raw;
    uint32_t slave;
    uint32_t clk_gate;
    uint32_t date;
    uint32_t data_buf[16];
} CpSpiCtrl;

typedef struct CpI2cCtrl {
    CardputerAdvState *parent;
    int unit; /* 0 or 1 */
    MemoryRegion mr;
    qemu_irq irq;

    uint32_t regs[0x100 / 4];
    uint8_t txfifo[64];
    uint32_t tx_head;
    uint32_t tx_tail;
    uint32_t tx_cnt;

    uint8_t rxfifo[64];
    uint32_t rx_head;
    uint32_t rx_tail;
    uint32_t rx_cnt;

    uint8_t cur_addr7;
    bool cur_is_read;
    bool cur_acked;
    uint8_t write_stage[128];
    uint32_t write_stage_len;
} CpI2cCtrl;

struct CardputerAdvState {
    DeviceState *intmatrix_dev;
    ESPGdmaState *gdma;
    ESPEfuseState *efuse;
    ESP32UARTState *uarts[3];

    CardputerShm *shm;
    int shm_fd;
    bool adv_profile;

    Tca8418State tca;
    Es8311State es8311;
    St7789State tft;
    bool prev_tft_rst;

    /* SSI bus + ssi-sd for MicroSD over SPI */
    SSIBus *sd_ssi_bus;
    DeviceState *ssi_sd_dev;
    qemu_irq ssi_sd_cs;
    bool sd_cs_asserted;
    bool has_sd_card;

    /* 54-pin ESP32-S3 GPIO + Matrix */
    MemoryRegion gpio_mr;
    qemu_irq gpio_irq;
    uint32_t gpio_bt_sel;
    uint32_t gpio_sdio_sel;
    uint64_t gpio_out;
    uint64_t gpio_enable;
    uint64_t gpio_status;
    uint64_t gpio_ext_in;      /* External input levels (default all 1s = pulled up) */
    uint64_t gpio_last_in;     /* Previous effective input levels for edge IRQs */
    uint32_t gpio_pin[CP_NUM_GPIOS];
    uint32_t func_in_sel[256];
    uint32_t func_out_sel[CP_NUM_GPIOS];

    /* 74HC138 Std keyboard matrix state */
    bool std_matrix_pressed[4][14];

    /* USB-Serial-JTAG CDC @ 0x60038000 */
    MemoryRegion usj_mr;
    qemu_irq usj_irq;
    uint32_t usj_int_raw;
    uint32_t usj_int_ena;
    uint32_t usj_conf0;
    uint8_t usj_rx_buf[256];
    uint32_t usj_rx_head;
    uint32_t usj_rx_tail;
    uint32_t usj_rx_cnt;

    /* GPSPI2 & GPSPI3 */
    CpSpiCtrl spi2;
    CpSpiCtrl spi3;

    /* I2C0 & I2C1 */
    CpI2cCtrl i2c[2];

    /* SENS / SARADC1 & SARADC2 */
    MemoryRegion sens_mr;
    MemoryRegion apb_saradc_mr;
    uint32_t sens_regs[0x400 / 4];
    uint32_t apb_saradc_regs[0x400 / 4];

    /* RMT TX completion stub @ DR_REG_RMT_BASE (0x60016000) for FastLED / IR TX */
    MemoryRegion rmt_mr;
    qemu_irq rmt_irq;
    uint32_t rmt_regs[0x1000 / 4];
    uint32_t rmt_int_raw;
    uint32_t rmt_int_ena;

    /* Safe-boot WDEV stub @ 0x3FF75000 */
    MemoryRegion wdev_mr;

    /* Virtual Radio/Trace MMIO Bridge @ 0x600DF000 */
    MemoryRegion bridge_mr;
    uint8_t bridge_text_buf[512];
    uint32_t bridge_text_len;
    uint8_t bridge_tx_kind;
    uint8_t bridge_tx_buf[1024];
    uint32_t bridge_tx_len;
    uint8_t bridge_rx_buf[1024];
    uint32_t bridge_rx_len;
    uint32_t bridge_rx_pos;
    uint8_t bridge_rx_kind;

    QEMUTimer *poll_timer;
};

static CardputerAdvState g_cp;

/* ==================== GPIO & Matrix Helpers ==================== */

static uint64_t cp_gpio_effective_in(CardputerAdvState *s)
{
    const uint64_t mask54 = ((1ULL << CP_NUM_GPIOS) - 1ULL);
    /* Output-enabled pins without peripheral override reflect gpio_out; input pins reflect gpio_ext_in */
    uint64_t val = (s->gpio_out & s->gpio_enable) | (s->gpio_ext_in & ~s->gpio_enable);
    return val & mask54;
}

static inline bool cp_gpio_get_out_pin(const CardputerAdvState *s, int pin)
{
    if (pin < 0 || pin >= CP_NUM_GPIOS) {
        return true;
    }
    if (s->gpio_enable & (1ULL << pin)) {
        return ((s->gpio_out >> pin) & 1ULL) != 0;
    }
    return ((s->gpio_ext_in >> pin) & 1ULL) != 0;
}

static void cp_gpio_update_irq(CardputerAdvState *s)
{
    uint64_t cur = cp_gpio_effective_in(s);
    uint64_t prev = s->gpio_last_in;

    for (int pin = 0; pin < CP_NUM_GPIOS; ++pin) {
        uint32_t cfg = s->gpio_pin[pin];
        uint32_t int_type = (cfg >> 7) & 0x7u;
        uint32_t int_ena = (cfg >> 13) & 0x1Fu;
        if (int_type == 0 || int_ena == 0) {
            continue;
        }
        bool p = ((prev >> pin) & 1ULL) != 0;
        bool c = ((cur >> pin) & 1ULL) != 0;
        bool trig = false;
        switch (int_type) {
        case 1: /* POSEDGE */
            trig = (!p && c);
            break;
        case 2: /* NEGEDGE */
            trig = (p && !c);
            break;
        case 3: /* ANYEDGE */
            trig = (p != c);
            break;
        case 4: /* LOW_LEVEL */
            trig = !c;
            break;
        case 5: /* HIGH_LEVEL */
            trig = c;
            break;
        default:
            break;
        }
        if (trig) {
            s->gpio_status |= (1ULL << pin);
        }
    }
    s->gpio_last_in = cur;

    bool any_pending = false;
    for (int pin = 0; pin < CP_NUM_GPIOS; ++pin) {
        if ((s->gpio_status & (1ULL << pin)) && (((s->gpio_pin[pin] >> 13) & 0x1Fu) != 0)) {
            any_pending = true;
            break;
        }
    }
    if (s->gpio_irq) {
        qemu_set_irq(s->gpio_irq, any_pending ? 1 : 0);
    }
}

static void cp_gpio_set_ext_pin(CardputerAdvState *s, int pin, bool high)
{
    if (pin < 0 || pin >= CP_NUM_GPIOS) {
        return;
    }
    uint64_t bit = (1ULL << pin);
    uint64_t next = high ? (s->gpio_ext_in | bit) : (s->gpio_ext_in & ~bit);
    if (next != s->gpio_ext_in) {
        s->gpio_ext_in = next;
        cp_gpio_update_irq(s);
    }
}

static void cp_update_std_matrix(CardputerAdvState *s)
{
    if (s->adv_profile) {
        return;
    }
    static const int ins[7] = {13, 15, 3, 4, 5, 6, 7};
    int b0 = cp_gpio_get_out_pin(s, 8) ? 1 : 0;
    int b1 = cp_gpio_get_out_pin(s, 9) ? 2 : 0;
    int b2 = cp_gpio_get_out_pin(s, 11) ? 4 : 0;
    int dec = b0 | b1 | b2;
    int raw_y = (dec > 3) ? (dec - 4) : dec;
    int target_row = 3 - raw_y;
    bool even_side = (dec > 3);

    for (int j = 0; j < 7; ++j) {
        int target_col = even_side ? (2 * j) : (2 * j + 1);
        bool pressed = (target_row >= 0 && target_row < 4 && target_col >= 0 && target_col < 14) &&
                       s->std_matrix_pressed[target_row][target_col];
        cp_gpio_set_ext_pin(s, ins[j], !pressed);
    }
}

static void cp_sync_sd_cs(CardputerAdvState *s, bool cs_low)
{
    if (!s->has_sd_card || !s->ssi_sd_cs) {
        return;
    }
    if (cs_low != s->sd_cs_asserted) {
        s->sd_cs_asserted = cs_low;
        /* ssi-sd uses SSI_CS_LOW: level 0 selects card, level 1 deselects & resets framing */
        qemu_set_irq(s->ssi_sd_cs, cs_low ? 0 : 1);
    }
}

static void cp_on_gpio_out_changed(CardputerAdvState *s)
{
    /* TFT_RST on GPIO 33 (active low) */
    bool rst_high = cp_gpio_get_out_pin(s, 33);
    if (!rst_high && s->prev_tft_rst) {
        st7789_reset(&s->tft);
    }
    s->prev_tft_rst = rst_high;

    /* TFT_BL on GPIO 38 */
    if (s->shm && (s->gpio_enable & (1ULL << 38))) {
        bool bl_on = ((s->gpio_out >> 38) & 1ULL) != 0;
        s->shm->backlight = bl_on ? 255 : 0;
    }

    /* SDCARD_CS on GPIO 12 */
    if (s->gpio_enable & (1ULL << 12)) {
        bool cs12_low = (((s->gpio_out >> 12) & 1ULL) == 0);
        cp_sync_sd_cs(s, cs12_low);
    }

    if (!s->adv_profile) {
        cp_update_std_matrix(s);
    }
    cp_gpio_update_irq(s);
}

static uint64_t cp_gpio_read(void *opaque, hwaddr addr, unsigned int size)
{
    CardputerAdvState *s = opaque;
    uint64_t eff_in = cp_gpio_effective_in(s);

    switch (addr) {
    case 0x00:
        return s->gpio_bt_sel;
    case 0x04:
        return (uint32_t)(s->gpio_out & 0xFFFFFFFFULL);
    case 0x10:
        return (uint32_t)((s->gpio_out >> 32) & 0x3FFFFFULL);
    case 0x1C:
        return s->gpio_sdio_sel;
    case 0x20:
        return (uint32_t)(s->gpio_enable & 0xFFFFFFFFULL);
    case 0x2C:
        return (uint32_t)((s->gpio_enable >> 32) & 0x3FFFFFULL);
    case 0x38:
        /* ESP32S3_STRAP_MODE_FLASH_BOOT = 0x0C (SPI boot) */
        return 0x0Cu;
    case 0x3C:
        return (uint32_t)(eff_in & 0xFFFFFFFFULL);
    case 0x40:
        return (uint32_t)((eff_in >> 32) & 0x3FFFFFULL);
    case 0x44:
    case 0x5C:
        return (uint32_t)(s->gpio_status & 0xFFFFFFFFULL);
    case 0x50:
    case 0x68:
        return (uint32_t)((s->gpio_status >> 32) & 0x3FFFFFULL);
    default:
        break;
    }

    if (addr >= 0x74 && addr < 0x74 + 4 * CP_NUM_GPIOS) {
        return s->gpio_pin[(addr - 0x74) / 4];
    }
    if (addr >= 0x154 && addr < 0x154 + 4 * 256) {
        return s->func_in_sel[(addr - 0x154) / 4];
    }
    if (addr >= 0x554 && addr < 0x554 + 4 * CP_NUM_GPIOS) {
        return s->func_out_sel[(addr - 0x554) / 4];
    }
    return 0;
}

static void cp_gpio_write(void *opaque, hwaddr addr, uint64_t value, unsigned int size)
{
    CardputerAdvState *s = opaque;
    uint32_t v = (uint32_t)value;

    switch (addr) {
    case 0x00:
        s->gpio_bt_sel = v;
        return;
    case 0x04:
        s->gpio_out = (s->gpio_out & ~0xFFFFFFFFULL) | (uint64_t)v;
        cp_on_gpio_out_changed(s);
        return;
    case 0x08:
        s->gpio_out |= (uint64_t)v;
        cp_on_gpio_out_changed(s);
        return;
    case 0x0C:
        s->gpio_out &= ~(uint64_t)v;
        cp_on_gpio_out_changed(s);
        return;
    case 0x10:
        s->gpio_out = (s->gpio_out & 0xFFFFFFFFULL) | (((uint64_t)(v & 0x3FFFFFu)) << 32);
        cp_on_gpio_out_changed(s);
        return;
    case 0x14:
        s->gpio_out |= (((uint64_t)(v & 0x3FFFFFu)) << 32);
        cp_on_gpio_out_changed(s);
        return;
    case 0x18:
        s->gpio_out &= ~(((uint64_t)(v & 0x3FFFFFu)) << 32);
        cp_on_gpio_out_changed(s);
        return;
    case 0x1C:
        s->gpio_sdio_sel = v;
        return;
    case 0x20:
        s->gpio_enable = (s->gpio_enable & ~0xFFFFFFFFULL) | (uint64_t)v;
        cp_on_gpio_out_changed(s);
        return;
    case 0x24:
        s->gpio_enable |= (uint64_t)v;
        cp_on_gpio_out_changed(s);
        return;
    case 0x28:
        s->gpio_enable &= ~(uint64_t)v;
        cp_on_gpio_out_changed(s);
        return;
    case 0x2C:
        s->gpio_enable = (s->gpio_enable & 0xFFFFFFFFULL) | (((uint64_t)(v & 0x3FFFFFu)) << 32);
        cp_on_gpio_out_changed(s);
        return;
    case 0x30:
        s->gpio_enable |= (((uint64_t)(v & 0x3FFFFFu)) << 32);
        cp_on_gpio_out_changed(s);
        return;
    case 0x34:
        s->gpio_enable &= ~(((uint64_t)(v & 0x3FFFFFu)) << 32);
        cp_on_gpio_out_changed(s);
        return;
    case 0x44:
        s->gpio_status = (s->gpio_status & ~0xFFFFFFFFULL) | (uint64_t)v;
        cp_gpio_update_irq(s);
        return;
    case 0x48:
        s->gpio_status |= (uint64_t)v;
        cp_gpio_update_irq(s);
        return;
    case 0x4C:
        s->gpio_status &= ~(uint64_t)v;
        cp_gpio_update_irq(s);
        return;
    case 0x50:
        s->gpio_status = (s->gpio_status & 0xFFFFFFFFULL) | (((uint64_t)(v & 0x3FFFFFu)) << 32);
        cp_gpio_update_irq(s);
        return;
    case 0x54:
        s->gpio_status |= (((uint64_t)(v & 0x3FFFFFu)) << 32);
        cp_gpio_update_irq(s);
        return;
    case 0x58:
        s->gpio_status &= ~(((uint64_t)(v & 0x3FFFFFu)) << 32);
        cp_gpio_update_irq(s);
        return;
    default:
        break;
    }

    if (addr >= 0x74 && addr < 0x74 + 4 * CP_NUM_GPIOS) {
        s->gpio_pin[(addr - 0x74) / 4] = v;
        cp_gpio_update_irq(s);
        return;
    }
    if (addr >= 0x154 && addr < 0x154 + 4 * 256) {
        s->func_in_sel[(addr - 0x154) / 4] = v;
        return;
    }
    if (addr >= 0x554 && addr < 0x554 + 4 * CP_NUM_GPIOS) {
        s->func_out_sel[(addr - 0x554) / 4] = v;
        return;
    }
}

static const MemoryRegionOps cp_gpio_ops = {
    .read = cp_gpio_read,
    .write = cp_gpio_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

/* ==================== USB-Serial-JTAG CDC @ 0x60038000 ==================== */

static void cp_usj_update_irq(CardputerAdvState *s)
{
    if (s->usj_irq) {
        qemu_set_irq(s->usj_irq, (s->usj_int_raw & s->usj_int_ena) ? 1 : 0);
    }
}

static uint64_t cp_usj_read(void *opaque, hwaddr addr, unsigned int size)
{
    CardputerAdvState *s = opaque;
    switch (addr) {
    case 0x00: /* EP1_REG: pop RX byte */
        if (s->usj_rx_cnt > 0) {
            uint8_t b = s->usj_rx_buf[s->usj_rx_tail];
            s->usj_rx_tail = (s->usj_rx_tail + 1) % sizeof(s->usj_rx_buf);
            s->usj_rx_cnt--;
            return b;
        }
        return 0;
    case 0x04: { /* EP1_CONF_REG: BIT(1)=IN_EP_DATA_FREE, BIT(2)=OUT_EP_DATA_AVAIL */
        uint32_t r = BIT(1);
        if (s->usj_rx_cnt > 0) {
            r |= BIT(2);
        }
        return r;
    }
    case 0x08: /* INT_RAW: USB host is connected (1 kHz SOF alive -> BIT(1)) */
        return s->usj_int_raw | BIT(1);
    case 0x0C: /* INT_ST */
        return s->usj_int_raw & s->usj_int_ena;
    case 0x10: /* INT_ENA */
        return s->usj_int_ena;
    case 0x18: /* CONF0 */
        return s->usj_conf0;
    case 0x24: /* FRAM_NUM_REG: live 1 kHz SOF frame counter for usb_serial_jtag_is_connected() */
        return (uint32_t)((qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) / 1000000ULL) & 0x7FFu);
    default:
        return 0;
    }
}

static void cp_usj_write(void *opaque, hwaddr addr, uint64_t value, unsigned int size)
{
    CardputerAdvState *s = opaque;
    uint32_t v = (uint32_t)value;

    switch (addr) {
    case 0x00: { /* EP1_REG: push TX byte to CardputerShm->serial_tx_ring */
        uint8_t b = (uint8_t)(v & 0xFFu);
        if (s->shm) {
            cardputer_ring_write(
                &s->shm->serial_tx_ring.head,
                &s->shm->serial_tx_ring.tail,
                s->shm->serial_tx_ring.data,
                CARDPUTER_SERIAL_TX_RING_SIZE,
                &b,
                1
            );
        }
        return;
    }
    case 0x04: /* EP1_CONF_REG: BIT(0) WR_DONE -> host immediately consumes FIFO */
        if (v & BIT(0)) {
            s->usj_int_raw |= BIT(3); /* SERIAL_IN_EMPTY_INT_RAW */
            cp_usj_update_irq(s);
        }
        return;
    case 0x10: /* INT_ENA */
        s->usj_int_ena = v;
        /* IN endpoint is always ready in emulator; assert IN_EMPTY when enabled so HWCDC drains tx_ring_buf */
        if (v & BIT(3)) {
            s->usj_int_raw |= BIT(3);
        }
        cp_usj_update_irq(s);
        return;
    case 0x14: /* INT_CLR */
        s->usj_int_raw &= ~v;
        if (s->usj_rx_cnt > 0) {
            s->usj_int_raw |= BIT(2);
        }
        cp_usj_update_irq(s);
        return;
    case 0x18:
        s->usj_conf0 = v;
        return;
    default:
        return;
    }
}

static const MemoryRegionOps cp_usj_ops = {
    .read = cp_usj_read,
    .write = cp_usj_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

/* ==================== GPSPI2 & GPSPI3 Controllers ==================== */

typedef enum {
    CP_SPI_TARGET_NONE = 0,
    CP_SPI_TARGET_ST7789,
    CP_SPI_TARGET_SDCARD,
} CpSpiTarget;

static bool cp_spi_mosi_routed_to_pin(const CardputerAdvState *s, int host_idx, int pin)
{
    if (pin < 0 || pin >= CP_NUM_GPIOS) {
        return false;
    }
    uint32_t sig = s->func_out_sel[pin] & 0x1FFu;
    if (host_idx == 3 && sig == S3_SIG_SPI3_D_OUT) {
        return true;
    }
    if (host_idx == 2 && sig == S3_SIG_FSPID_OUT) {
        return true;
    }
    return false;
}

static bool cp_spi_hw_cs_routed_to_pin(const CardputerAdvState *s, int host_idx, int pin)
{
    if (pin < 0 || pin >= CP_NUM_GPIOS) {
        return false;
    }
    uint32_t sig = s->func_out_sel[pin] & 0x1FFu;
    if (host_idx == 3 && sig == S3_SIG_SPI3_CS0_OUT) {
        return true;
    }
    if (host_idx == 2 && sig == S3_SIG_FSPICS0_OUT) {
        return true;
    }
    return false;
}

static CpSpiTarget cp_spi_resolve_target(CardputerAdvState *s, CpSpiCtrl *spi)
{
    /* Check MicroSD (MOSI=14, MISO=39, SCK=40, CS=12) FIRST when GPIO CS=12 is actively LOW,
     * because both TFT_eSPI and sdcardSPI can share SPI3_HOST on ESP32-S3. */
    bool mosi_is_sd = cp_spi_mosi_routed_to_pin(s, spi->host_idx, 14);
    if (mosi_is_sd && s->has_sd_card) {
        bool hw_cs12 = cp_spi_hw_cs_routed_to_pin(s, spi->host_idx, 12) && ((spi->misc & BIT(0)) == 0);
        bool gpio_cs12_low = (s->gpio_enable & (1ULL << 12)) && (((s->gpio_out >> 12) & 1ULL) == 0);
        if (gpio_cs12_low || hw_cs12) {
            return CP_SPI_TARGET_SDCARD;
        }
    }

    /* ST7789 TFT uses MOSI=35, SCLK=36, CS=37, DC=34 */
    bool mosi_is_tft = cp_spi_mosi_routed_to_pin(s, spi->host_idx, 35);
    bool tft_cs_low = !cp_gpio_get_out_pin(s, 37) || cp_spi_hw_cs_routed_to_pin(s, spi->host_idx, 37);
    if (mosi_is_tft && tft_cs_low) {
        return CP_SPI_TARGET_ST7789;
    }

    return CP_SPI_TARGET_NONE;
}

static void cp_spi_update_irq(CpSpiCtrl *spi)
{
    bool pending = (spi->dma_int_raw & spi->dma_int_ena) != 0;
    if (spi->irq) {
        qemu_set_irq(spi->irq, pending ? 1 : 0);
    }
    if (spi->dma_irq) {
        qemu_set_irq(spi->dma_irq, pending ? 1 : 0);
    }
}

static uint8_t cp_spi_xfer_byte(CardputerAdvState *s, CpSpiTarget target, bool dc_data, uint8_t tx)
{
    if (target == CP_SPI_TARGET_ST7789) {
        st7789_spi_byte(&s->tft, dc_data, tx);
        return 0x00;
    }
    if (target == CP_SPI_TARGET_SDCARD && s->sd_ssi_bus) {
        return (uint8_t)ssi_transfer(s->sd_ssi_bus, tx);
    }
    return 0xFFu;
}

static void cp_spi_execute_usr(CpSpiCtrl *spi)
{
    CardputerAdvState *s = spi->parent;
    CpSpiTarget target = cp_spi_resolve_target(s, spi);
    bool dc_data = cp_gpio_get_out_pin(s, 34);
    bool gpio_cs12_low = (s->gpio_enable & (1ULL << 12)) && (((s->gpio_out >> 12) & 1ULL) == 0);
    bool hw_cs12 = (target == CP_SPI_TARGET_SDCARD) && !gpio_cs12_low &&
                   cp_spi_hw_cs_routed_to_pin(s, spi->host_idx, 12) &&
                   ((spi->misc & BIT(0)) == 0);

    if (hw_cs12) {
        cp_sync_sd_cs(s, true);
    }

    /* Optional COMMAND phase */
    if (spi->user & BIT(31)) {
        uint32_t cmd_bits = ((spi->user2 >> 28) & 0xFu) + 1u;
        uint32_t cmd_bytes = (cmd_bits + 7u) / 8u;
        uint16_t cmd_val = (uint16_t)(spi->user2 & 0xFFFFu);
        for (uint32_t i = 0; i < cmd_bytes; ++i) {
            cp_spi_xfer_byte(s, target, dc_data, (uint8_t)((cmd_val >> (8 * i)) & 0xFFu));
        }
    }

    /* Optional ADDR phase (MSB first in ESP32-S3 SPI ADDR register) */
    if (spi->user & BIT(30)) {
        uint32_t addr_bits = ((spi->user1 >> 27) & 0x1Fu) + 1u;
        uint32_t addr_bytes = (addr_bits + 7u) / 8u;
        for (uint32_t i = 0; i < addr_bytes && i < 4; ++i) {
            uint8_t b = (uint8_t)((spi->addr >> (24 - 8 * i)) & 0xFFu);
            cp_spi_xfer_byte(s, target, dc_data, b);
        }
    }

    bool has_mosi = (spi->user & BIT(27)) != 0;
    bool has_miso = (spi->user & BIT(28)) != 0;
    if (has_mosi || has_miso) {
        uint32_t total_bits = (spi->ms_dlen & 0x3FFFFu) + 1u;
        uint32_t total_bytes = (total_bits + 7u) / 8u;
        bool use_dma_tx = (spi->dma_conf & BIT(28)) != 0;
        bool use_dma_rx = (spi->dma_conf & BIT(27)) != 0;

        if ((use_dma_tx || use_dma_rx) && s->gdma) {
            uint8_t *tx_buf = g_malloc0(MAX(total_bytes, 4u));
            uint8_t *rx_buf = g_malloc0(MAX(total_bytes, 4u));
            if (use_dma_tx) {
                uint32_t out_chan = 0;
                if (esp_gdma_get_channel_periph(s->gdma, spi->gdma_periph, ESP_GDMA_OUT_IDX, &out_chan)) {
                    esp_gdma_read_channel(s->gdma, out_chan, tx_buf, total_bytes);
                }
            } else {
                memset(tx_buf, 0xFF, total_bytes);
            }
            for (uint32_t i = 0; i < total_bytes; ++i) {
                rx_buf[i] = cp_spi_xfer_byte(s, target, dc_data, has_mosi ? tx_buf[i] : 0xFFu);
            }
            if (use_dma_rx && has_miso) {
                uint32_t in_chan = 0;
                if (esp_gdma_get_channel_periph(s->gdma, spi->gdma_periph, ESP_GDMA_IN_IDX, &in_chan)) {
                    esp_gdma_write_channel(s->gdma, in_chan, rx_buf, total_bytes);
                }
            }
            g_free(tx_buf);
            g_free(rx_buf);
        } else {
            uint32_t capped = MIN(total_bytes, 64u);
            uint32_t mosi_off = (spi->user & BIT(25)) ? 32u : 0u;
            uint32_t miso_off = (spi->user & BIT(24)) ? 32u : 0u;
            uint8_t raw_w[64];
            memcpy(raw_w, spi->data_buf, 64);

            for (uint32_t i = 0; i < capped; ++i) {
                uint8_t tx = has_mosi ? raw_w[(mosi_off + i) & 63u] : 0xFFu;
                uint8_t rx = cp_spi_xfer_byte(s, target, dc_data, tx);
                if (has_miso) {
                    raw_w[(miso_off + i) & 63u] = rx;
                }
            }
            if (has_miso) {
                memcpy(spi->data_buf, raw_w, 64);
            }
        }
    }

    if (hw_cs12 && ((spi->misc & BIT(30)) == 0)) {
        cp_sync_sd_cs(s, false);
    }

    if (target == CP_SPI_TARGET_SDCARD && s->shm && s->has_sd_card) {
        s->shm->flags |= CARDPUTER_FLAG_SD_MOUNTED;
    }

    spi->dma_int_raw |= BIT(12); /* SPI_TRANS_DONE_INT_RAW */
    cp_spi_update_irq(spi);
}

static uint64_t cp_spi_read(void *opaque, hwaddr addr, unsigned int size)
{
    CpSpiCtrl *spi = opaque;
    switch (addr) {
    case 0x00:
        return spi->cmd;
    case 0x04:
        return spi->addr;
    case 0x08:
        return spi->ctrl;
    case 0x0C:
        return spi->clock;
    case 0x10:
        return spi->user;
    case 0x14:
        return spi->user1;
    case 0x18:
        return spi->user2;
    case 0x1C:
        return spi->ms_dlen;
    case 0x20:
        return spi->misc;
    case 0x24:
        return spi->din_mode;
    case 0x28:
        return spi->din_num;
    case 0x2C:
        return spi->dout_mode;
    case 0x30:
        return spi->dma_conf | BIT(0) | BIT(1);
    case 0x34:
        return spi->dma_int_ena;
    case 0x3C:
        return spi->dma_int_raw;
    case 0x40:
        return spi->dma_int_raw & spi->dma_int_ena;
    case 0xE0:
        return spi->slave;
    case 0xE8:
        return spi->clk_gate;
    case 0xF0:
        return spi->date;
    default:
        if (addr >= 0x98 && addr < 0x98 + 64) {
            uint32_t idx = (addr - 0x98) / 4;
            uint32_t shift = ((addr - 0x98) & 3u) * 8u;
            return (spi->data_buf[idx] >> shift);
        }
        return 0;
    }
}

static void cp_spi_write(void *opaque, hwaddr addr, uint64_t value, unsigned int size)
{
    CpSpiCtrl *spi = opaque;
    uint32_t v = (uint32_t)value;

    switch (addr) {
    case 0x00:
        /* SPI_UPDATE (BIT 23) and SPI_USR (BIT 24) auto-clear upon completion */
        spi->cmd = v & ~(BIT(23) | BIT(24));
        if (v & BIT(24)) {
            cp_spi_execute_usr(spi);
        }
        return;
    case 0x04:
        spi->addr = v;
        return;
    case 0x08:
        spi->ctrl = v;
        return;
    case 0x0C:
        spi->clock = v;
        return;
    case 0x10:
        spi->user = v;
        return;
    case 0x14:
        spi->user1 = v;
        return;
    case 0x18:
        spi->user2 = v;
        return;
    case 0x1C:
        spi->ms_dlen = v;
        return;
    case 0x20:
        spi->misc = v;
        return;
    case 0x24:
        spi->din_mode = v;
        return;
    case 0x28:
        spi->din_num = v;
        return;
    case 0x2C:
        spi->dout_mode = v;
        return;
    case 0x30:
        spi->dma_conf = v & ~BIT(31);
        return;
    case 0x34:
        spi->dma_int_ena = v;
        cp_spi_update_irq(spi);
        return;
    case 0x38:
        spi->dma_int_raw &= ~v;
        cp_spi_update_irq(spi);
        return;
    case 0x3C:
        spi->dma_int_raw = v;
        cp_spi_update_irq(spi);
        return;
    case 0x44:
        spi->dma_int_raw |= v;
        cp_spi_update_irq(spi);
        return;
    case 0xE0:
        spi->slave = v;
        return;
    case 0xE8:
        spi->clk_gate = v;
        return;
    case 0xF0:
        spi->date = v;
        return;
    default:
        if (addr >= 0x98 && addr < 0x98 + 64) {
            uint32_t off = (uint32_t)(addr - 0x98);
            uint8_t *bytes = (uint8_t *)spi->data_buf;
            for (unsigned int i = 0; i < size && (off + i) < 64; ++i) {
                bytes[off + i] = (uint8_t)((value >> (8 * i)) & 0xFFu);
            }
        }
        return;
    }
}

static const MemoryRegionOps cp_spi_ops = {
    .read = cp_spi_read,
    .write = cp_spi_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

/* ==================== ESP32-S3 I2C0 & I2C1 Controllers ==================== */

static void cp_sync_tca8418_irq(CardputerAdvState *s)
{
    if (!s->adv_profile) {
        return;
    }
    bool irq_low = tca8418_irq_active(&s->tca);
    if (s->shm) {
        if (irq_low) {
            s->shm->flags |= CARDPUTER_FLAG_TCA8418_IRQ_LOW;
        } else {
            s->shm->flags &= ~CARDPUTER_FLAG_TCA8418_IRQ_LOW;
        }
    }
    cp_gpio_set_ext_pin(s, 11, !irq_low);
}

static void cp_sync_es8311_flags(CardputerAdvState *s)
{
    if (!s->shm) {
        return;
    }
    if (es8311_speaker_enabled(&s->es8311)) {
        s->shm->flags |= CARDPUTER_FLAG_ES8311_SPKR_ON;
    } else {
        s->shm->flags &= ~CARDPUTER_FLAG_ES8311_SPKR_ON;
    }
    if (es8311_mic_enabled(&s->es8311)) {
        s->shm->flags |= CARDPUTER_FLAG_ES8311_MIC_ON;
    } else {
        s->shm->flags &= ~CARDPUTER_FLAG_ES8311_MIC_ON;
    }
}

static bool cp_i2c_on_adv_bus(const CardputerAdvState *s, int unit)
{
    if (!s->adv_profile) {
        return false;
    }
    int scl_sig = (unit == 0) ? S3_SIG_I2CEXT0_SCL_IN : S3_SIG_I2CEXT1_SCL_IN;
    int sda_sig = (unit == 0) ? S3_SIG_I2CEXT0_SDA_IN : S3_SIG_I2CEXT1_SDA_IN;
    uint32_t scl_pin = s->func_in_sel[scl_sig] & 0x3Fu;
    uint32_t sda_pin = s->func_in_sel[sda_sig] & 0x3Fu;
    return (sda_pin == 8 && scl_pin == 9);
}

static void cp_i2c_update_irq(CpI2cCtrl *c)
{
    uint32_t st = c->regs[0x20 / 4] & c->regs[0x28 / 4];
    if (c->irq) {
        qemu_set_irq(c->irq, st ? 1 : 0);
    }
}

static uint8_t cp_i2c_tx_pop(CpI2cCtrl *c)
{
    if (c->tx_cnt == 0) {
        return 0;
    }
    uint8_t b = c->txfifo[c->tx_tail];
    c->tx_tail = (c->tx_tail + 1) % sizeof(c->txfifo);
    c->tx_cnt--;
    return b;
}

static void cp_i2c_rx_push(CpI2cCtrl *c, uint8_t b)
{
    if (c->rx_cnt >= sizeof(c->rxfifo)) {
        return;
    }
    c->rxfifo[c->rx_head] = b;
    c->rx_head = (c->rx_head + 1) % sizeof(c->rxfifo);
    c->rx_cnt++;
}

static void cp_i2c_flush_write_stage(CpI2cCtrl *c)
{
    CardputerAdvState *s = c->parent;
    if (!c->cur_acked || c->cur_is_read || c->write_stage_len == 0) {
        c->write_stage_len = 0;
        return;
    }
    if (c->cur_addr7 == TCA8418_I2C_DEFAULT_ADDR) {
        tca8418_i2c_write(&s->tca, c->write_stage, c->write_stage_len);
        cp_sync_tca8418_irq(s);
    } else if (c->cur_addr7 == ES8311_I2C_DEFAULT_ADDR) {
        es8311_i2c_write(&s->es8311, c->write_stage, c->write_stage_len);
        cp_sync_es8311_flags(s);
    }
    c->write_stage_len = 0;
}

static void cp_i2c_execute_commands(CpI2cCtrl *c)
{
    CardputerAdvState *s = c->parent;
    bool on_adv_pins = cp_i2c_on_adv_bus(s, c->unit);
    bool expect_addr = false;

    for (int i = 0; i < 8; ++i) {
        uint32_t cmd = c->regs[(0x58 / 4) + i];
        if (cmd & BIT(31)) {
            /* Already marked done by previous segment before END */
            continue;
        }
        uint32_t byte_num = cmd & 0xFFu;
        bool ack_en = ((cmd >> 8) & 1u) != 0;
        uint32_t ack_exp = (cmd >> 9) & 1u;
        uint32_t op = (cmd >> 11) & 0x7u;

        if (op == S3_I2C_CMD_RESTART) {
            cp_i2c_flush_write_stage(c);
            expect_addr = true;
            c->regs[(0x58 / 4) + i] |= BIT(31);
            continue;
        }

        if (op == S3_I2C_CMD_WRITE) {
            for (uint32_t b_idx = 0; b_idx < byte_num; ++b_idx) {
                uint8_t val = cp_i2c_tx_pop(c);
                if (expect_addr) {
                    expect_addr = false;
                    c->cur_addr7 = val >> 1;
                    c->cur_is_read = (val & 1u) != 0;
                    c->write_stage_len = 0;
                    c->cur_acked = on_adv_pins &&
                                   (c->cur_addr7 == TCA8418_I2C_DEFAULT_ADDR ||
                                    c->cur_addr7 == ES8311_I2C_DEFAULT_ADDR);
                    uint32_t got_ack_level = c->cur_acked ? 0u : 1u; /* 0 = ACK, 1 = NACK */
                    if (ack_en && got_ack_level != ack_exp) {
                        c->regs[0x20 / 4] |= S3_I2C_INT_NACK | S3_I2C_INT_TRANS_COMPLETE;
                        c->regs[(0x58 / 4) + i] |= BIT(31);
                        cp_i2c_update_irq(c);
                        return;
                    }
                } else if (c->cur_acked && !c->cur_is_read) {
                    if (c->write_stage_len < sizeof(c->write_stage)) {
                        c->write_stage[c->write_stage_len++] = val;
                    }
                } else if (ack_en && ack_exp == 0) {
                    c->regs[0x20 / 4] |= S3_I2C_INT_NACK | S3_I2C_INT_TRANS_COMPLETE;
                    c->regs[(0x58 / 4) + i] |= BIT(31);
                    cp_i2c_update_irq(c);
                    return;
                }
            }
            c->regs[(0x58 / 4) + i] |= BIT(31);
            continue;
        }

        if (op == S3_I2C_CMD_READ) {
            cp_i2c_flush_write_stage(c);
            uint8_t tmp[64];
            uint32_t n = MIN(byte_num, (uint32_t)sizeof(tmp));
            memset(tmp, 0xFF, n);
            if (c->cur_acked && c->cur_is_read && n > 0) {
                if (c->cur_addr7 == TCA8418_I2C_DEFAULT_ADDR) {
                    tca8418_i2c_read(&s->tca, tmp, n);
                    cp_sync_tca8418_irq(s);
                } else if (c->cur_addr7 == ES8311_I2C_DEFAULT_ADDR) {
                    es8311_i2c_read(&s->es8311, tmp, n);
                }
            }
            for (uint32_t k = 0; k < n; ++k) {
                cp_i2c_rx_push(c, tmp[k]);
            }
            c->regs[(0x58 / 4) + i] |= BIT(31);
            continue;
        }

        if (op == S3_I2C_CMD_STOP) {
            cp_i2c_flush_write_stage(c);
            c->cur_acked = false;
            c->regs[(0x58 / 4) + i] |= BIT(31);
            c->regs[0x20 / 4] |= S3_I2C_INT_TRANS_COMPLETE;
            break;
        }

        if (op == S3_I2C_CMD_END) {
            cp_i2c_flush_write_stage(c);
            c->regs[(0x58 / 4) + i] |= BIT(31);
            c->regs[0x20 / 4] |= S3_I2C_INT_END_DETECT;
            break;
        }
    }

    cp_i2c_update_irq(c);
}

static uint64_t cp_i2c_read(void *opaque, hwaddr addr, unsigned int size)
{
    CpI2cCtrl *c = opaque;
    switch (addr) {
    case 0x08: { /* I2C_SR_REG */
        uint32_t resp = c->cur_acked ? 0u : BIT(0);
        return resp | ((c->rx_cnt & 0x3Fu) << 8) | ((c->tx_cnt & 0x3Fu) << 18);
    }
    case 0x14: /* I2C_FIFO_ST_REG */
        return (c->rx_tail & 0x1Fu) | ((c->rx_head & 0x1Fu) << 5) |
               ((c->tx_tail & 0x1Fu) << 10) | ((c->tx_head & 0x1Fu) << 15);
    case 0x1C: /* I2C_DATA_REG */
        if (c->rx_cnt > 0) {
            uint8_t b = c->rxfifo[c->rx_tail];
            c->rx_tail = (c->rx_tail + 1) % sizeof(c->rxfifo);
            c->rx_cnt--;
            return b;
        }
        return 0;
    case 0x20: /* I2C_INT_RAW_REG */
        return c->regs[0x20 / 4];
    case 0x28: /* I2C_INT_ENA_REG */
        return c->regs[0x28 / 4];
    case 0x2C: /* I2C_INT_STATUS_REG */
        return c->regs[0x20 / 4] & c->regs[0x28 / 4];
    case 0xF8: /* I2C_DATE_REG */
        return 0x20070201u;
    default:
        if (addr < 0x100) {
            return c->regs[addr / 4];
        }
        if (addr >= 0x180 && addr < 0x180 + 64) {
            uint32_t idx = (addr - 0x180) / 4;
            return c->rxfifo[idx & 63u];
        }
        return 0;
    }
}

static void cp_i2c_write(void *opaque, hwaddr addr, uint64_t value, unsigned int size)
{
    CpI2cCtrl *c = opaque;
    uint32_t v = (uint32_t)value;

    switch (addr) {
    case 0x04: /* I2C_CTR_REG */
        if (v & BIT(10)) { /* FSM_RST */
            c->cur_acked = false;
            c->write_stage_len = 0;
        }
        c->regs[0x04 / 4] = v & ~(BIT(5) | BIT(10) | BIT(11));
        if (v & BIT(5)) { /* TRANS_START */
            c->regs[0x20 / 4] |= S3_I2C_INT_TRANS_START;
            cp_i2c_execute_commands(c);
        }
        return;
    case 0x18: /* I2C_FIFO_CONF_REG */
        if (v & BIT(12)) { /* RX_FIFO_RST */
            c->rx_head = c->rx_tail = c->rx_cnt = 0;
        }
        if (v & BIT(13)) { /* TX_FIFO_RST */
            c->tx_head = c->tx_tail = c->tx_cnt = 0;
        }
        c->regs[0x18 / 4] = v;
        return;
    case 0x1C: /* I2C_DATA_REG */
        if (c->tx_cnt < sizeof(c->txfifo)) {
            c->txfifo[c->tx_head] = (uint8_t)(v & 0xFFu);
            c->tx_head = (c->tx_head + 1) % sizeof(c->txfifo);
            c->tx_cnt++;
        }
        return;
    case 0x24: /* I2C_INT_CLR_REG */
        c->regs[0x20 / 4] &= ~v;
        cp_i2c_update_irq(c);
        return;
    case 0x28: /* I2C_INT_ENA_REG */
        c->regs[0x28 / 4] = v;
        cp_i2c_update_irq(c);
        return;
    default:
        if (addr < 0x100) {
            c->regs[addr / 4] = v;
        } else if (addr >= 0x100 && addr < 0x100 + 64) {
            uint32_t idx = (addr - 0x100) / 4;
            if (idx < sizeof(c->txfifo)) {
                c->txfifo[idx] = (uint8_t)(v & 0xFFu);
                if (idx + 1 > c->tx_cnt) {
                    c->tx_cnt = idx + 1;
                    c->tx_head = c->tx_cnt % sizeof(c->txfifo);
                }
            }
        }
        return;
    }
}

static const MemoryRegionOps cp_i2c_ops = {
    .read = cp_i2c_read,
    .write = cp_i2c_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

/* ==================== SENS / SARADC1 Battery Sensing ==================== */

static uint16_t cp_battery_adc_raw12(const CardputerAdvState *s)
{
    uint32_t bat_mv = (s->shm && s->shm->battery_mv > 0) ? s->shm->battery_mv : 4120u;
    uint32_t pin_mv = bat_mv / 2u; /* 2:1 resistor divider on Cardputer GPIO 10 */
    /* Match zeroed eFuse curve-fitting calibration (~850 mV @ raw 1900 on 11dB atten3 => ~2.235 raw/mV) */
    uint32_t raw = (pin_mv * 1900u) / 1450u;
    if (raw > 4095u) {
        raw = 4095u;
    }
    return (uint16_t)raw;
}

static uint64_t cp_sens_read(void *opaque, hwaddr addr, unsigned int size)
{
    CardputerAdvState *s = opaque;
    if (addr == 0x0C) { /* SENS_SAR_MEAS1_CTRL2_REG */
        uint32_t base = s->sens_regs[0x0C / 4] & 0xFFFE0000u;
        return base | BIT(16) | cp_battery_adc_raw12(s);
    }
    if (addr == 0x30) { /* SENS_SAR_MEAS2_CTRL2_REG */
        uint32_t base = s->sens_regs[0x30 / 4] & 0xFFFE0000u;
        return base | BIT(16) | cp_battery_adc_raw12(s);
    }
    if (addr == 0x40) { /* SENS_SAR_SLAVE_ADDR1_REG: meas_status bits [29:22] must be 0 (idle) */
        return s->sens_regs[0x40 / 4] & 0x003FFFFFu;
    }
    if (addr == 0x50) { /* SENS_SAR_TSENS_CTRL_REG: always ready */
        return s->sens_regs[0x50 / 4] | BIT(8) | 128u;
    }
    if (addr < sizeof(s->sens_regs)) {
        return s->sens_regs[addr / 4];
    }
    return 0;
}

static void cp_sens_write(void *opaque, hwaddr addr, uint64_t value, unsigned int size)
{
    CardputerAdvState *s = opaque;
    if (addr < sizeof(s->sens_regs)) {
        s->sens_regs[addr / 4] = (uint32_t)value;
    }
}

static const MemoryRegionOps cp_sens_ops = {
    .read = cp_sens_read,
    .write = cp_sens_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static uint64_t cp_apb_saradc_read(void *opaque, hwaddr addr, unsigned int size)
{
    CardputerAdvState *s = opaque;
    if (addr == 0x3C || addr == 0x40) { /* apb_saradc1/2_data_status */
        return cp_battery_adc_raw12(s);
    }
    if (addr < sizeof(s->apb_saradc_regs)) {
        return s->apb_saradc_regs[addr / 4];
    }
    return 0;
}

static void cp_apb_saradc_write(void *opaque, hwaddr addr, uint64_t value, unsigned int size)
{
    CardputerAdvState *s = opaque;
    if (addr < sizeof(s->apb_saradc_regs)) {
        s->apb_saradc_regs[addr / 4] = (uint32_t)value;
    }
}

static const MemoryRegionOps cp_apb_saradc_ops = {
    .read = cp_apb_saradc_read,
    .write = cp_apb_saradc_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

/* ==================== RMT TX Completion Stub @ 0x60016000 ==================== */

static void cp_rmt_update_irq(CardputerAdvState *s)
{
    if (s->rmt_irq) {
        qemu_set_irq(s->rmt_irq, (s->rmt_int_raw & s->rmt_int_ena) ? 1 : 0);
    }
}

static uint64_t cp_rmt_read(void *opaque, hwaddr addr, unsigned int size)
{
    CardputerAdvState *s = opaque;
    switch (addr) {
    case 0x70: /* RMT_INT_RAW_REG */
        return s->rmt_int_raw;
    case 0x74: /* RMT_INT_ST_REG */
        return s->rmt_int_raw & s->rmt_int_ena;
    case 0x78: /* RMT_INT_ENA_REG */
        return s->rmt_int_ena;
    default:
        if (addr < sizeof(s->rmt_regs)) {
            return s->rmt_regs[addr / 4];
        }
        return 0;
    }
}

static void cp_rmt_write(void *opaque, hwaddr addr, uint64_t value, unsigned int size)
{
    CardputerAdvState *s = opaque;
    uint32_t v = (uint32_t)value;

    if (addr >= 0x20 && addr <= 0x2C && (addr & 3u) == 0) {
        /* RMT_CH0..3CONF0_REG */
        uint32_t ch = (uint32_t)((addr - 0x20) / 4);
        s->rmt_regs[addr / 4] = v & ~BIT(0);
        if (v & BIT(0)) { /* TX_START_CHn -> complete immediately and signal TX_END */
            s->rmt_int_raw |= BIT(ch);
            cp_rmt_update_irq(s);
        }
        return;
    }
    if (addr == 0x78) { /* RMT_INT_ENA_REG */
        s->rmt_int_ena = v;
        cp_rmt_update_irq(s);
        return;
    }
    if (addr == 0x7C) { /* RMT_INT_CLR_REG */
        s->rmt_int_raw &= ~v;
        cp_rmt_update_irq(s);
        return;
    }
    if (addr < sizeof(s->rmt_regs)) {
        s->rmt_regs[addr / 4] = v;
    }
}

static const MemoryRegionOps cp_rmt_ops = {
    .read = cp_rmt_read,
    .write = cp_rmt_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

/* ==================== Safe-Boot WDEV & Virtual MMIO Bridge (0x600DF000) ==================== */

static uint64_t cp_wdev_read(void *opaque, hwaddr addr, unsigned int size)
{
    return 0;
}

static void cp_wdev_write(void *opaque, hwaddr addr, uint64_t value, unsigned int size)
{
}

static const MemoryRegionOps cp_wdev_ops = {
    .read = cp_wdev_read,
    .write = cp_wdev_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static bool cp_bridge_load_next_rx(CardputerAdvState *s)
{
    if (!s->shm) {
        return false;
    }
    if (s->bridge_rx_pos < s->bridge_rx_len) {
        return true;
    }
    uint32_t h = __atomic_load_n(&s->shm->radio_rx_ring.head, __ATOMIC_ACQUIRE);
    uint32_t t = s->shm->radio_rx_ring.tail;
    if (h - t < 3u) {
        return false;
    }
    uint8_t hdr[3];
    cardputer_ring_read(
        &s->shm->radio_rx_ring.head,
        &s->shm->radio_rx_ring.tail,
        s->shm->radio_rx_ring.data,
        CARDPUTER_RADIO_RING_SIZE,
        hdr,
        3
    );
    uint16_t plen = (uint16_t)hdr[0] | ((uint16_t)hdr[1] << 8);
    s->bridge_rx_kind = hdr[2];
    uint32_t body_len = (plen > 0) ? (uint32_t)(plen - 1u) : 0u;
    uint32_t to_read = MIN(body_len, (uint32_t)sizeof(s->bridge_rx_buf));
    if (to_read > 0) {
        cardputer_ring_read(
            &s->shm->radio_rx_ring.head,
            &s->shm->radio_rx_ring.tail,
            s->shm->radio_rx_ring.data,
            CARDPUTER_RADIO_RING_SIZE,
            s->bridge_rx_buf,
            to_read
        );
    }
    if (body_len > to_read) {
        uint8_t discard[64];
        uint32_t rem = body_len - to_read;
        while (rem > 0) {
            uint32_t chunk = MIN(rem, (uint32_t)sizeof(discard));
            uint32_t got = cardputer_ring_read(
                &s->shm->radio_rx_ring.head,
                &s->shm->radio_rx_ring.tail,
                s->shm->radio_rx_ring.data,
                CARDPUTER_RADIO_RING_SIZE,
                discard,
                chunk
            );
            if (got == 0) {
                break;
            }
            rem -= got;
        }
    }
    s->bridge_rx_len = to_read;
    s->bridge_rx_pos = 0;
    return true;
}

static uint64_t cp_bridge_read(void *opaque, hwaddr addr, unsigned int size)
{
    CardputerAdvState *s = opaque;
    switch (addr) {
    case 0x00: /* MAGIC */
        return CARDPUTER_BRIDGE_MAGIC;
    case 0x04: /* PROFILE */
        return s->adv_profile ? CARDPUTER_PROFILE_ADV : CARDPUTER_PROFILE_STD;
    case 0x20: /* RADIO_RX_STATUS: bit 31 = packet ready, bits [23:16] = kind, bits [15:0] = remaining bytes */
        if (cp_bridge_load_next_rx(s)) {
            uint32_t rem = s->bridge_rx_len - s->bridge_rx_pos;
            return BIT(31) | ((uint32_t)s->bridge_rx_kind << 16) | (rem & 0xFFFFu);
        }
        return 0;
    case 0x24: /* RADIO_RX_BYTE: pop next byte of current RX packet */
        if (s->bridge_rx_pos < s->bridge_rx_len) {
            return s->bridge_rx_buf[s->bridge_rx_pos++];
        }
        return 0;
    default:
        return 0;
    }
}

static void cp_bridge_write(void *opaque, hwaddr addr, uint64_t value, unsigned int size)
{
    CardputerAdvState *s = opaque;
    uint32_t v = (uint32_t)value;
    if (!s->shm) {
        return;
    }

    switch (addr) {
    case 0x08: /* FREE_HEAP */
        s->shm->free_heap = v;
        return;
    case 0x0C: /* MIN_FREE_HEAP */
        s->shm->min_free_heap = v;
        return;
    case 0x10: { /* TEXT_CHAR: stream line into CardputerShm->text_ring */
        uint8_t ch = (uint8_t)(v & 0xFFu);
        if (s->bridge_text_len < sizeof(s->bridge_text_buf)) {
            s->bridge_text_buf[s->bridge_text_len++] = ch;
        }
        if (ch == '\n' || s->bridge_text_len == sizeof(s->bridge_text_buf)) {
            cardputer_ring_write(
                &s->shm->text_ring.head,
                &s->shm->text_ring.tail,
                s->shm->text_ring.data,
                CARDPUTER_TEXT_RING_SIZE,
                s->bridge_text_buf,
                s->bridge_text_len
            );
            s->bridge_text_len = 0;
        }
        return;
    }
    case 0x14: /* TEXT_CLEAR */
        cardputer_ring_write(
            &s->shm->text_ring.head,
            &s->shm->text_ring.tail,
            s->shm->text_ring.data,
            CARDPUTER_TEXT_RING_SIZE,
            (const uint8_t *)"__CLEAR__\n",
            10
        );
        s->bridge_text_len = 0;
        return;
    case 0x28: /* RADIO_RX_ACK: discard/advance current RX packet */
        s->bridge_rx_pos = s->bridge_rx_len = 0;
        return;
    case 0x30: /* RADIO_TX_BEGIN (kind) */
        s->bridge_tx_kind = (uint8_t)(v & 0xFFu);
        s->bridge_tx_len = 0;
        return;
    case 0x34: /* RADIO_TX_BYTE */
        if (s->bridge_tx_len < sizeof(s->bridge_tx_buf)) {
            s->bridge_tx_buf[s->bridge_tx_len++] = (uint8_t)(v & 0xFFu);
        }
        return;
    case 0x38: { /* RADIO_TX_COMMIT */
        uint16_t plen = (uint16_t)(s->bridge_tx_len + 1u);
        uint8_t hdr[3] = {
            (uint8_t)(plen & 0xFFu),
            (uint8_t)((plen >> 8) & 0xFFu),
            s->bridge_tx_kind,
        };
        cardputer_ring_write(
            &s->shm->radio_tx_ring.head,
            &s->shm->radio_tx_ring.tail,
            s->shm->radio_tx_ring.data,
            CARDPUTER_RADIO_RING_SIZE,
            hdr,
            3
        );
        if (s->bridge_tx_len > 0) {
            cardputer_ring_write(
                &s->shm->radio_tx_ring.head,
                &s->shm->radio_tx_ring.tail,
                s->shm->radio_tx_ring.data,
                CARDPUTER_RADIO_RING_SIZE,
                s->bridge_tx_buf,
                s->bridge_tx_len
            );
        }
        s->bridge_tx_len = 0;
        return;
    }
    case 0x40: /* RGB_LED_COLOR */
        s->shm->rgb_led_color = v;
        return;
    case 0x44: /* IR_TX_CODE */
        s->shm->last_ir_code = v;
        s->shm->ir_tx_count++;
        return;
    default:
        return;
    }
}

static const MemoryRegionOps cp_bridge_ops = {
    .read = cp_bridge_read,
    .write = cp_bridge_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

/* ==================== Periodic SHM Stimulus Pump ==================== */

static void cp_decode_raw_key_to_matrix(uint8_t keyvalue, int *row, int *col)
{
    uint8_t u = keyvalue % 10;
    uint8_t t = keyvalue / 10;
    if (u >= 1 && u <= 8 && t <= 6) {
        uint8_t u0 = u - 1;
        *row = u0 & 0x03;
        *col = (t << 1) | (u0 >> 2);
    } else {
        *row = -1;
        *col = -1;
    }
}

static void cp_inject_uart_rx_byte(ESP32UARTState *u, uint8_t byte)
{
    if (!u || u->rx_cnt >= UART_FIFO_LENGTH) {
        return;
    }
    u->rx_mem[u->rx_wr] = byte;
    u->rx_wr = (u->rx_wr + 1) % UART_FIFO_LENGTH;
    u->rx_cnt++;
    u->rxfifo_tout = true;
    esp32_uart_update_irq(u);
}

static ESP32UARTState *cp_find_gps_uart(CardputerAdvState *s)
{
    /* Check which UART has RXD connected to GPIO 15 (ADV built-in GPS) or GPIO 1/2 (Grove GPS) */
    uint32_t u1_pin = s->func_in_sel[S3_SIG_U1RXD_IN] & 0x3Fu;
    uint32_t u1_en = (s->func_in_sel[S3_SIG_U1RXD_IN] >> 7) & 1u;
    if (u1_en && (u1_pin == 15 || u1_pin == 1 || u1_pin == 2)) {
        return s->uarts[1];
    }
    uint32_t u2_pin = s->func_in_sel[S3_SIG_U2RXD_IN] & 0x3Fu;
    uint32_t u2_en = (s->func_in_sel[S3_SIG_U2RXD_IN] >> 7) & 1u;
    if (u2_en && (u2_pin == 15 || u2_pin == 1 || u2_pin == 2)) {
        return s->uarts[2];
    }
    return NULL;
}

static void cp_poll_timer_cb(void *opaque)
{
    CardputerAdvState *s = opaque;
    if (s->shm) {
        /* 1. GPIO 0 shoulder button (active low) */
        cp_gpio_set_ext_pin(s, 0, s->shm->gpio0_pressed ? false : true);

        /* 2. Key events -> TCA8418 FIFO + GPIO 11 IRQ (ADV) or 74HC138 GPIO matrix (Std) */
        uint8_t kev = 0;
        while (cardputer_ring_read(
                   &s->shm->key_ring.head,
                   &s->shm->key_ring.tail,
                   s->shm->key_ring.data,
                   CARDPUTER_KEY_RING_SIZE,
                   &kev,
                   1) == 1) {
            uint8_t raw_code = kev & 0x7Fu;
            bool pressed = (kev & 0x80u) != 0;
            if (s->adv_profile) {
                tca8418_push_key(&s->tca, raw_code, pressed);
                cp_sync_tca8418_irq(s);
            } else {
                int r = -1, c = -1;
                cp_decode_raw_key_to_matrix(raw_code, &r, &c);
                if (r >= 0 && r < 4 && c >= 0 && c < 14) {
                    s->std_matrix_pressed[r][c] = pressed;
                    cp_update_std_matrix(s);
                }
            }
        }

        /* 3. Host serial RX -> USB-Serial-JTAG EP1 OUT + UART0 RX */
        while (s->usj_rx_cnt < sizeof(s->usj_rx_buf)) {
            uint8_t sb = 0;
            if (cardputer_ring_read(
                    &s->shm->serial_rx_ring.head,
                    &s->shm->serial_rx_ring.tail,
                    s->shm->serial_rx_ring.data,
                    CARDPUTER_SERIAL_RX_RING_SIZE,
                    &sb,
                    1) != 1) {
                break;
            }
            s->usj_rx_buf[s->usj_rx_head] = sb;
            s->usj_rx_head = (s->usj_rx_head + 1) % sizeof(s->usj_rx_buf);
            s->usj_rx_cnt++;
            s->usj_int_raw |= BIT(2); /* SERIAL_OUT_RECV_PKT_INT_RAW */
            cp_usj_update_irq(s);
            cp_inject_uart_rx_byte(s->uarts[0], sb);
        }

        /* 4. GPS NMEA RX -> UART1/UART2 routed via GPIO Matrix */
        ESP32UARTState *gps_uart = cp_find_gps_uart(s);
        if (gps_uart) {
            while (gps_uart->rx_cnt < UART_FIFO_LENGTH - 4) {
                uint8_t gb = 0;
                if (cardputer_ring_read(
                        &s->shm->gps_rx_ring.head,
                        &s->shm->gps_rx_ring.tail,
                        s->shm->gps_rx_ring.data,
                        CARDPUTER_GPS_RX_RING_SIZE,
                        &gb,
                        1) != 1) {
                    break;
                }
                cp_inject_uart_rx_byte(gps_uart, gb);
            }
        }
    }

    timer_mod(s->poll_timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 2000000ULL); /* 2 ms */
}

/* ==================== Public Hook Invoked from esp32s3_machine_init() ==================== */

void esp32s3_cardputer_adv_init(
    Object *soc_obj,
    MemoryRegion *sys_mem,
    DeviceState *intmatrix_dev,
    ESPGdmaState *gdma,
    ESPEfuseState *efuse,
    ESP32UARTState *uart0,
    ESP32UARTState *uart1,
    ESP32UARTState *uart2
);

void esp32s3_cardputer_adv_init(
    Object *soc_obj,
    MemoryRegion *sys_mem,
    DeviceState *intmatrix_dev,
    ESPGdmaState *gdma,
    ESPEfuseState *efuse,
    ESP32UARTState *uart0,
    ESP32UARTState *uart1,
    ESP32UARTState *uart2
) {
    CardputerAdvState *s = &g_cp;
    memset(s, 0, sizeof(*s));

    s->intmatrix_dev = intmatrix_dev;
    s->gdma = gdma;
    s->efuse = efuse;
    s->uarts[0] = uart0;
    s->uarts[1] = uart1;
    s->uarts[2] = uart2;
    s->shm_fd = -1;

    const char *prof_env = getenv("CARDPUTER_PROFILE");
    s->adv_profile = !(prof_env && g_ascii_strcasecmp(prof_env, "std") == 0);

#ifdef __EMSCRIPTEN__
    static CardputerShm s_wasm_qemu_shm;
    memset(&s_wasm_qemu_shm, 0, sizeof(s_wasm_qemu_shm));
    s_wasm_qemu_shm.magic = CARDPUTER_SHM_MAGIC;
    s_wasm_qemu_shm.version = CARDPUTER_SHM_VERSION;
    s_wasm_qemu_shm.width = CARDPUTER_FB_WIDTH;
    s_wasm_qemu_shm.height = CARDPUTER_FB_HEIGHT;
    s_wasm_qemu_shm.profile = s->adv_profile ? CARDPUTER_PROFILE_ADV : CARDPUTER_PROFILE_STD;
    s_wasm_qemu_shm.battery_mv = 4120;
    s_wasm_qemu_shm.backlight = 255;
    s->shm = &s_wasm_qemu_shm;
#else
    const char *shm_path = getenv("CARDPUTER_SHM_PATH");
    if (shm_path && shm_path[0] != '\0') {
        s->shm_fd = open(shm_path, O_RDWR | O_CREAT, 0600);
        if (s->shm_fd >= 0) {
            struct stat st;
            if (fstat(s->shm_fd, &st) != 0 || (size_t)st.st_size < sizeof(CardputerShm)) {
                if (ftruncate(s->shm_fd, sizeof(CardputerShm)) != 0) {
                    warn_report("cardputer-adv: failed to resize SHM %s", shm_path);
                }
            }
            void *ptr = mmap(NULL, sizeof(CardputerShm), PROT_READ | PROT_WRITE, MAP_SHARED, s->shm_fd, 0);
            if (ptr != MAP_FAILED) {
                s->shm = (CardputerShm *)ptr;
                if (s->shm->magic != CARDPUTER_SHM_MAGIC) {
                    memset(s->shm, 0, sizeof(CardputerShm));
                    s->shm->magic = CARDPUTER_SHM_MAGIC;
                    s->shm->version = CARDPUTER_SHM_VERSION;
                    s->shm->width = CARDPUTER_FB_WIDTH;
                    s->shm->height = CARDPUTER_FB_HEIGHT;
                    s->shm->profile = s->adv_profile ? CARDPUTER_PROFILE_ADV : CARDPUTER_PROFILE_STD;
                    s->shm->battery_mv = 4120;
                    s->shm->backlight = 255;
                }
            }
        }
    }
#endif

    static uint16_t fallback_fb[CARDPUTER_FB_PIXELS];
    tca8418_init(&s->tca);
    es8311_init(&s->es8311);
    st7789_init(&s->tft, s->shm ? s->shm->fb_rgb565 : fallback_fb);
    if (s->shm) {
        st7789_attach_seq(&s->tft, &s->shm->frame_seq);
    }
    s->prev_tft_rst = true;

    /* Seed ESP32-S3 eFuse BLOCK2 with BLK_VERSION_MAJOR=1 so ESP-IDF ADC1 curve-fitting calibration succeeds */
    if (s->efuse) {
        s->efuse->efuses.blocks.rd_mac_spi_sys_3 |= (1u << 24); /* BLK_VERSION_MINOR = 1 */
        s->efuse->efuses.blocks.rd_sys_part1_data4 |= 1u;       /* BLK_VERSION_MAJOR = 1 (ADC calib ver 1) */
        s->efuse->efuses_internal.blocks = s->efuse->efuses.blocks;
    }

    /* 1. 54-pin GPIO + Matrix @ 0x60004000 (priority 10 overrides upstream 32-pin stub) */
    s->gpio_ext_in = ((1ULL << CP_NUM_GPIOS) - 1ULL);
    s->gpio_last_in = s->gpio_ext_in;
    for (int i = 0; i < CP_NUM_GPIOS; ++i) {
        s->func_out_sel[i] = 0x100u; /* Default direct GPIO output */
    }
    s->gpio_irq = qdev_get_gpio_in(intmatrix_dev, ETS_GPIO_INTR_SOURCE);
    memory_region_init_io(&s->gpio_mr, soc_obj, &cp_gpio_ops, s, "cardputer.gpio", 0x1000);
    memory_region_add_subregion_overlap(sys_mem, DR_REG_GPIO_BASE, &s->gpio_mr, 10);

    /* 2. USB-Serial-JTAG CDC @ 0x60038000 (priority 10 overrides upstream no-op jtag stub) */
    s->usj_int_raw = BIT(1) | BIT(3); /* SOF_INT_RAW | SERIAL_IN_EMPTY */
    s->usj_irq = qdev_get_gpio_in(intmatrix_dev, ETS_USB_SERIAL_JTAG_INTR_SOURCE);
    memory_region_init_io(&s->usj_mr, soc_obj, &cp_usj_ops, s, "cardputer.usj", 0x1000);
    memory_region_add_subregion_overlap(sys_mem, DR_REG_USB_SERIAL_JTAG_BASE, &s->usj_mr, 10);

    /* 3. SSI SD card adapter attached to IF_SD drive 0 (if provided via -drive if=sd,...) */
    s->sd_ssi_bus = ssi_create_bus(DEVICE(soc_obj), "cardputer-sd-ssi");
    DriveInfo *sd_dinfo = drive_get(IF_SD, 0, 0);
    if (sd_dinfo) {
        s->ssi_sd_dev = qdev_new("ssi-sd");
        qdev_realize_and_unref(s->ssi_sd_dev, BUS(s->sd_ssi_bus), &error_fatal);
        s->ssi_sd_cs = qdev_get_gpio_in_named(s->ssi_sd_dev, SSI_GPIO_CS, 0);
        /* Deassert CS initially (level 1 for active-low CS) */
        qemu_set_irq(s->ssi_sd_cs, 1);

        DeviceState *card = qdev_new(TYPE_SD_CARD_SPI);
        qdev_prop_set_drive_err(card, "drive", blk_by_legacy_dinfo(sd_dinfo), &error_fatal);
        BusState *sdbus = qdev_get_child_bus(s->ssi_sd_dev, "sd-bus");
        qdev_realize_and_unref(card, sdbus, &error_fatal);
        s->has_sd_card = true;
    }

    /* 4. GPSPI2 @ 0x60024000 & GPSPI3 @ 0x60025000 */
    s->spi2.parent = s;
    s->spi2.host_idx = 2;
    s->spi2.gdma_periph = GDMA_SPI2;
    s->spi2.date = 0x2006220u;
    s->spi2.irq = qdev_get_gpio_in(intmatrix_dev, ETS_SPI2_INTR_SOURCE);
    s->spi2.dma_irq = qdev_get_gpio_in(intmatrix_dev, ETS_SPI2_DMA_INTR_SOURCE);
    memory_region_init_io(&s->spi2.mr, soc_obj, &cp_spi_ops, &s->spi2, "cardputer.spi2", 0x1000);
    memory_region_add_subregion_overlap(sys_mem, DR_REG_SPI2_BASE, &s->spi2.mr, 10);

    s->spi3.parent = s;
    s->spi3.host_idx = 3;
    s->spi3.gdma_periph = GDMA_SPI3;
    s->spi3.date = 0x2006220u;
    s->spi3.irq = qdev_get_gpio_in(intmatrix_dev, ETS_SPI3_INTR_SOURCE);
    s->spi3.dma_irq = qdev_get_gpio_in(intmatrix_dev, ETS_SPI3_DMA_INTR_SOURCE);
    memory_region_init_io(&s->spi3.mr, soc_obj, &cp_spi_ops, &s->spi3, "cardputer.spi3", 0x1000);
    memory_region_add_subregion_overlap(sys_mem, DR_REG_SPI3_BASE, &s->spi3.mr, 10);

    /* 5. I2C0 @ 0x60013000 & I2C1 @ 0x60027000 */
    for (int u = 0; u < 2; ++u) {
        s->i2c[u].parent = s;
        s->i2c[u].unit = u;
        s->i2c[u].irq = qdev_get_gpio_in(
            intmatrix_dev,
            (u == 0) ? ETS_I2C_EXT0_INTR_SOURCE : ETS_I2C_EXT1_INTR_SOURCE
        );
        char mr_name[32];
        snprintf(mr_name, sizeof(mr_name), "cardputer.i2c%d", u);
        memory_region_init_io(&s->i2c[u].mr, soc_obj, &cp_i2c_ops, &s->i2c[u], mr_name, 0x1000);
        memory_region_add_subregion_overlap(
            sys_mem,
            (u == 0) ? DR_REG_I2C_EXT_BASE : DR_REG_I2C1_EXT_BASE,
            &s->i2c[u].mr,
            10
        );
    }

    /* 6. SENS @ 0x60008800 & APB_SARADC @ 0x60040000 */
    s->sens_regs[0x14 / 4] = 0xFFFFFFFFu;
    s->sens_regs[0x38 / 4] = 0xFFFFFFFFu;
    memory_region_init_io(&s->sens_mr, soc_obj, &cp_sens_ops, s, "cardputer.sens", 0x400);
    memory_region_add_subregion_overlap(sys_mem, DR_REG_SENS_BASE, &s->sens_mr, 10);

    memory_region_init_io(&s->apb_saradc_mr, soc_obj, &cp_apb_saradc_ops, s, "cardputer.apb_saradc", 0x400);
    memory_region_add_subregion_overlap(sys_mem, DR_REG_APB_SARADC_BASE, &s->apb_saradc_mr, 10);

    /* 6b. RMT TX completion stub @ 0x60016000 (overrides unimp esp32s3.rmt) */
    s->rmt_irq = qdev_get_gpio_in(intmatrix_dev, ETS_RMT_INTR_SOURCE);
    memory_region_init_io(&s->rmt_mr, soc_obj, &cp_rmt_ops, s, "cardputer.rmt", 0x1000);
    memory_region_add_subregion_overlap(sys_mem, DR_REG_RMT_BASE, &s->rmt_mr, 10);

    /* 7. Safe-boot WDEV MMIO stub @ 0x3FF75000 (64 KB) */
    memory_region_init_io(&s->wdev_mr, soc_obj, &cp_wdev_ops, s, "cardputer.wdev", 0x10000);
    memory_region_add_subregion_overlap(sys_mem, DR_REG_WDEV_BASE, &s->wdev_mr, -1);

    /* 8. Virtual Radio/Trace MMIO Bridge @ 0x600DF000 */
    memory_region_init_io(&s->bridge_mr, soc_obj, &cp_bridge_ops, s, "cardputer.bridge", 0x400);
    memory_region_add_subregion_overlap(sys_mem, CARDPUTER_BRIDGE_BASE, &s->bridge_mr, 10);

    /* 9. 2 ms virtual-clock polling timer for SHM stimuli */
    s->poll_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, cp_poll_timer_cb, s);
    timer_mod(s->poll_timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 2000000ULL);
}

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE uint16_t *cardputer_qemu_fb_ptr(void)
{
    return g_cp.shm ? g_cp.shm->fb_rgb565 : NULL;
}

EMSCRIPTEN_KEEPALIVE uint32_t cardputer_qemu_frame_seq(void)
{
    return g_cp.shm ? (uint32_t)g_cp.shm->frame_seq : 0u;
}

EMSCRIPTEN_KEEPALIVE uint32_t cardputer_qemu_flags(void)
{
    return g_cp.shm ? g_cp.shm->flags : 0u;
}

EMSCRIPTEN_KEEPALIVE uint32_t cardputer_qemu_battery_mv(void)
{
    return g_cp.shm ? (uint32_t)g_cp.shm->battery_mv : 4120u;
}

EMSCRIPTEN_KEEPALIVE void cardputer_qemu_push_key(uint8_t raw_code, int pressed)
{
    if (!g_cp.shm) return;
    uint8_t ev = (raw_code & 0x7Fu) | (pressed ? 0x80u : 0x00u);
    cardputer_ring_write(
        &g_cp.shm->key_ring.head,
        &g_cp.shm->key_ring.tail,
        g_cp.shm->key_ring.data,
        CARDPUTER_KEY_RING_SIZE,
        &ev,
        1
    );
}

EMSCRIPTEN_KEEPALIVE void cardputer_qemu_set_g0(int pressed)
{
    if (g_cp.shm) {
        g_cp.shm->gpio0_pressed = pressed ? 1 : 0;
    }
}

EMSCRIPTEN_KEEPALIVE void cardputer_qemu_set_battery_mv(int mv)
{
    if (g_cp.shm) {
        if (mv < 0) mv = 0;
        if (mv > 5000) mv = 5000;
        g_cp.shm->battery_mv = (uint16_t)mv;
    }
}

EMSCRIPTEN_KEEPALIVE void cardputer_qemu_serial_rx(const uint8_t *buf, int len)
{
    if (!g_cp.shm || !buf || len <= 0) return;
    cardputer_ring_write(
        &g_cp.shm->serial_rx_ring.head,
        &g_cp.shm->serial_rx_ring.tail,
        g_cp.shm->serial_rx_ring.data,
        CARDPUTER_SERIAL_RX_RING_SIZE,
        buf,
        (uint32_t)len
    );
}

EMSCRIPTEN_KEEPALIVE int cardputer_qemu_serial_tx_drain(uint8_t *out_buf, int max_len)
{
    if (!g_cp.shm || !out_buf || max_len <= 0) return 0;
    return (int)cardputer_ring_read(
        &g_cp.shm->serial_tx_ring.head,
        &g_cp.shm->serial_tx_ring.tail,
        g_cp.shm->serial_tx_ring.data,
        CARDPUTER_SERIAL_TX_RING_SIZE,
        out_buf,
        (uint32_t)max_len
    );
}
#endif
