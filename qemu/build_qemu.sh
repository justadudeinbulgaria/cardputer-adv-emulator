#!/usr/bin/env bash
set -euo pipefail

EMU_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
QEMU_SRC="${EMU_ROOT}/build/qemu-src"
QEMU_BUILD="${EMU_ROOT}/build/qemu"
PIO_VENV="${EMU_ROOT}/build/pio-venv"

mkdir -p "${EMU_ROOT}/build"

# Ensure a Python venv with meson + ninja is available without touching system Python
if [[ ! -x "${PIO_VENV}/bin/python" ]]; then
    if [[ -x "/opt/homebrew/opt/python@3.12/bin/python3.12" ]]; then
        /opt/homebrew/opt/python@3.12/bin/python3.12 -m venv "${PIO_VENV}"
    else
        python3 -m venv "${PIO_VENV}"
    fi
fi

if [[ ! -x "${PIO_VENV}/bin/meson" ]]; then
    "${PIO_VENV}/bin/pip" install --quiet "meson>=1.5" ninja
fi

export PATH="${PIO_VENV}/bin:/opt/homebrew/bin:/usr/local/bin:${PATH}"

QEMU_COMMIT="093b0c343e5457f16ead57d89cf2a75361cf3acf"

if [[ ! -d "${QEMU_SRC}/.git" ]]; then
    git clone --depth 1 https://github.com/espressif/qemu.git "${QEMU_SRC}"
    git -C "${QEMU_SRC}" fetch --depth 1 origin "${QEMU_COMMIT}" || true
    git -C "${QEMU_SRC}" checkout --detach "${QEMU_COMMIT}" || true
fi

# Copy Cardputer ADV peripheral & shared hardware models into hw/xtensa/
cp -f "${EMU_ROOT}/qemu/hw/esp32s3_cardputer_adv.c" "${QEMU_SRC}/hw/xtensa/esp32s3_cardputer_adv.c"
cp -f "${EMU_ROOT}/common/cardputer_shm.h"          "${QEMU_SRC}/hw/xtensa/cardputer_shm.h"
cp -f "${EMU_ROOT}/common/tca8418_model.h"          "${QEMU_SRC}/hw/xtensa/tca8418_model.h"
cp -f "${EMU_ROOT}/common/tca8418_model.c"          "${QEMU_SRC}/hw/xtensa/tca8418_model.c"
cp -f "${EMU_ROOT}/common/es8311_model.h"           "${QEMU_SRC}/hw/xtensa/es8311_model.h"
cp -f "${EMU_ROOT}/common/es8311_model.c"           "${QEMU_SRC}/hw/xtensa/es8311_model.c"
cp -f "${EMU_ROOT}/common/st7789_model.h"           "${QEMU_SRC}/hw/xtensa/st7789_model.h"
cp -f "${EMU_ROOT}/common/st7789_model.c"           "${QEMU_SRC}/hw/xtensa/st7789_model.c"

# Idempotently patch hw/xtensa/{Kconfig, meson.build, esp32s3.c}
"${PIO_VENV}/bin/python" - "${QEMU_SRC}" <<'PYEOF'
import sys
from pathlib import Path

qsrc = Path(sys.argv[1])

# 1. hw/xtensa/Kconfig: enable SSI_SD on XTENSA_ESP32S3
kconfig = qsrc / "hw/xtensa/Kconfig"
ktxt = kconfig.read_text(encoding="utf-8")
if "select SSI_SD" not in ktxt:
    ktxt = ktxt.replace(
        "config XTENSA_ESP32S3\n    bool\n    default y\n    depends on XTENSA\n    select SSI\n",
        "config XTENSA_ESP32S3\n    bool\n    default y\n    depends on XTENSA\n    select SSI\n    select SSI_SD\n",
    )
    kconfig.write_text(ktxt, encoding="utf-8")

# 2. hw/xtensa/meson.build: compile Cardputer ADV device & shared C models
mbuild = qsrc / "hw/xtensa/meson.build"
mtxt = mbuild.read_text(encoding="utf-8")
if "esp32s3_cardputer_adv.c" not in mtxt:
    mtxt = mtxt.replace(
        "  'esp32s3.c',\n))",
        "  'esp32s3.c',\n  'esp32s3_cardputer_adv.c',\n  'tca8418_model.c',\n  'es8311_model.c',\n  'st7789_model.c',\n))",
    )
    mbuild.write_text(mtxt, encoding="utf-8")

# 3. hw/xtensa/esp32s3.c:
#    - extend ss->iomem catch-all from 0xd1000 to 0xfe000 (covers 0x60000000..0x600FDFFF safely)
#    - route IF_SD drive 0 to Cardputer SPI MicroSD (ssi-sd) instead of ss->sdmmc
#    - invoke esp32s3_cardputer_adv_init(...)
s3 = qsrc / "hw/xtensa/esp32s3.c"
stxt = s3.read_text(encoding="utf-8")

if "esp32s3_cardputer_adv_init" not in stxt:
    decl = """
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
"""
    stxt = stxt.replace("OBJECT_DECLARE_SIMPLE_TYPE(Esp32s3MachineState, ESP32S3_MACHINE)",
                        "OBJECT_DECLARE_SIMPLE_TYPE(Esp32s3MachineState, ESP32S3_MACHINE)\n" + decl)

    stxt = stxt.replace(
        'memory_region_init_io(&ss->iomem, OBJECT(&ss->cpu[0]), &esp32s3_io_ops,\n                          NULL, "esp32s3.iomem", 0xd1000);',
        'memory_region_init_io(&ss->iomem, OBJECT(&ss->cpu[0]), &esp32s3_io_ops,\n                          NULL, "esp32s3.iomem", 0xfe000);',
    )

    hook_call = """    /* Cardputer ADV / Std board peripherals (SPI2/SPI3 ST7789 & ssi-sd, I2C TCA8418 & ES8311, 54-pin GPIO, USJ, ADC1, 0x600DF000 bridge) */
    esp32s3_cardputer_adv_init(
        OBJECT(ss),
        sys_mem,
        intmatrix_dev,
        ESP_GDMA(&ss->gdma),
        ESP_EFUSE(&ss->efuse),
        ESP32_UART(&ss->uart[0]),
        ESP32_UART(&ss->uart[1]),
        ESP32_UART(&ss->uart[2])
    );"""

    stxt = stxt.replace("    esp32s3_machine_init_sd(ss);", hook_call)
    s3.write_text(stxt, encoding="utf-8")

def replace_once(text: str, old: str, new: str, label: str) -> str:
    if old not in text:
        raise RuntimeError(f"QEMU patch anchor not found for {label}: {old!r}")
    return text.replace(old, new, 1)

# Fix upstream hw/sd/ssi-sd.c CMD58 (READ_OCR) returning hardcoded R1=1 (IDLE)
# even after ACMD41 transitioned the card out of idle (which broke Arduino-ESP32 SD.begin).
ssi_sd = qsrc / "hw/sd/ssi-sd.c"
sdtxt = ssi_sd.read_text(encoding="utf-8")
if "bool in_idle;" not in sdtxt:
    sdtxt = replace_once(sdtxt, "    int32_t stopping;\n    SDBus sdbus;", "    int32_t stopping;\n    bool in_idle;\n    SDBus sdbus;", "ssi-sd.c in_idle field")
    sdtxt = replace_once(
        sdtxt,
        "                s->response[0] = 1;\n                memcpy(&s->response[1], longresp, 4);",
        "                s->response[0] = (s->cmd == 58 && !s->in_idle) ? 0 : 1;\n                memcpy(&s->response[1], longresp, 4);",
        "ssi-sd.c CMD58 R1",
    )
    sdtxt = replace_once(
        sdtxt,
        "                if (((cardstatus >> 9) & 0xf) < 4)\n                    status |= SSI_SDR_IDLE;",
        "                if (((cardstatus >> 9) & 0xf) < 4)\n                    status |= SSI_SDR_IDLE;\n                s->in_idle = ((status & SSI_SDR_IDLE) != 0);",
        "ssi-sd.c track in_idle",
    )
    sdtxt = replace_once(sdtxt, "    s->stopping = 0;\n}", "    s->stopping = 0;\n    s->in_idle = true;\n}", "ssi-sd.c reset in_idle")
    ssi_sd.write_text(sdtxt, encoding="utf-8")

# Fix upstream hw/sd/sd.c SPI CMD9 (SEND_CSD) & CMD10 (SEND_CID) rejecting sd_transfer_state,
# and CMD13 (SEND_STATUS) returning sd_r2_s (16-byte CSD) instead of sd_r1 (4-byte card status
# that ssi-sd.c formats into the 2-byte SPI R2 status response).
sd_c = qsrc / "hw/sd/sd.c"
sdc_txt = sd_c.read_text(encoding="utf-8")
if "sd->state != sd_standby_state && sd->state != sd_transfer_state" not in sdc_txt:
    sdc_txt = replace_once(
        sdc_txt,
        "static sd_rsp_type_t spi_cmd_SEND_CSD(SDState *sd, SDRequest req)\n{\n    if (sd->state != sd_standby_state) {",
        "static sd_rsp_type_t spi_cmd_SEND_CSD(SDState *sd, SDRequest req)\n{\n    if (sd->state != sd_standby_state && sd->state != sd_transfer_state) {",
        "sd.c spi_cmd_SEND_CSD",
    )
    sdc_txt = replace_once(
        sdc_txt,
        "static sd_rsp_type_t spi_cmd_SEND_CID(SDState *sd, SDRequest req)\n{\n    if (sd->state != sd_standby_state) {",
        "static sd_rsp_type_t spi_cmd_SEND_CID(SDState *sd, SDRequest req)\n{\n    if (sd->state != sd_standby_state && sd->state != sd_transfer_state) {",
        "sd.c spi_cmd_SEND_CID",
    )
if "    if (sd_is_spi(sd)) {\n        return sd_r2_s;\n    }" in sdc_txt:
    sdc_txt = replace_once(
        sdc_txt,
        "    if (sd_is_spi(sd)) {\n        return sd_r2_s;\n    }",
        "    if (sd_is_spi(sd)) {\n        return sd_r1;\n    }",
        "sd.c CMD13 sd_r1",
    )
assert "sd->state != sd_standby_state && sd->state != sd_transfer_state" in sdc_txt
assert "    if (sd_is_spi(sd)) {\n        return sd_r1;\n    }" in sdc_txt
sd_c.write_text(sdc_txt, encoding="utf-8")
PYEOF

if [[ ! -f "${QEMU_BUILD}/build.ninja" ]] || ! grep -q "gcrypt" "${QEMU_BUILD}/config-host.mak" 2>/dev/null; then
    rm -rf "${QEMU_BUILD}"
    mkdir -p "${QEMU_BUILD}"
    (
        cd "${QEMU_BUILD}"
        "${QEMU_SRC}/configure" \
            --python="${PIO_VENV}/bin/python" \
            --target-list=xtensa-softmmu \
            --without-default-features \
            --enable-tcg \
            --enable-system \
            --enable-gcrypt \
            --disable-docs \
            --disable-tools \
            --disable-guest-agent \
            --audio-drv-list=
    )
fi

ninja -C "${QEMU_BUILD}" qemu-system-xtensa
ls -lh "${QEMU_BUILD}/qemu-system-xtensa"
