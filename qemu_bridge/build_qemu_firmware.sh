#!/usr/bin/env bash
set -euo pipefail

# Out-of-tree builder for the opt-in QEMU MMIO virtual-radio firmware image.
# Leaves the hardware firmware repository 100% untouched (zero modified or untracked tracked files).

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
EMU_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

if [[ -n "${BRUCEMOD_FIRMWARE_DIR:-}" ]]; then
    FW_ROOT="$(cd "${BRUCEMOD_FIRMWARE_DIR}" && pwd)"
elif [[ -d "${EMU_ROOT}/../brucemod-alpha-main" ]]; then
    FW_ROOT="$(cd "${EMU_ROOT}/../brucemod-alpha-main" && pwd)"
else
    FW_ROOT="$(cd "${EMU_ROOT}/../brucemod-cardputer-adv" && pwd)"
fi

PIO_BIN="pio"
if [[ -x "/var/root/.platformio/penv/bin/pio" ]]; then
    PIO_BIN="/var/root/.platformio/penv/bin/pio"
elif [[ -x "${HOME}/.platformio/penv/bin/pio" ]]; then
    PIO_BIN="${HOME}/.platformio/penv/bin/pio"
fi

OUT_DIR="${EMU_ROOT}/build/qemu-fw"
mkdir -p "${OUT_DIR}"

# Stage qemu_bridge sources into an untracked .pio/qemu_bridge_stage dir inside FW_ROOT/.pio (already gitignored)
STAGE_DIR="${FW_ROOT}/.pio/qemu_bridge_stage"
mkdir -p "${STAGE_DIR}"
cp -f "${SCRIPT_DIR}/qemu_mmio_bridge.h" "${STAGE_DIR}/qemu_mmio_bridge.h"
cp -f "${SCRIPT_DIR}/qemu_mmio_bridge.cpp" "${STAGE_DIR}/qemu_mmio_bridge.cpp"

TMP_INI="${FW_ROOT}/.pio/platformio.qemu-overlay.ini"
PIO_QEMU_BUILD_DIR="${OUT_DIR}/pio_build"
mkdir -p "${PIO_QEMU_BUILD_DIR}"
cat > "${TMP_INI}" <<EOF
[platformio]
build_dir = ${PIO_QEMU_BUILD_DIR}
extra_configs =
    ${FW_ROOT}/platformio.ini
    ${FW_ROOT}/boards/*.ini
    ${FW_ROOT}/boards/*/*.ini

[env:m5stack-cardputer-qemu]
extends = env:m5stack-cardputer
build_src_filter =
    \${env:m5stack-cardputer.build_src_filter}
    +<../.pio/qemu_bridge_stage>
build_flags =
    \${env:m5stack-cardputer.build_flags}
    -I.pio/qemu_bridge_stage
    -DCARDPUTER_QEMU_BRIDGE=1
    -Wl,--wrap=esp_wifi_scan_start
    -Wl,--wrap=esp_wifi_scan_get_ap_num
    -Wl,--wrap=esp_wifi_scan_get_ap_records
    -Wl,--wrap=esp_wifi_set_promiscuous
    -Wl,--wrap=esp_wifi_set_promiscuous_rx_cb
    -Wl,--wrap=esp_wifi_80211_tx
    -Wl,--wrap=_ZN10tft_logger10fillScreenEl
    -Wl,--wrap=_ZN10tft_logger10drawStringERK6Stringllh
    -Wl,--wrap=_ZN10tft_logger16drawCentreStringERK6Stringllh
    -Wl,--wrap=_ZN10tft_logger15drawRightStringERK6Stringllh
    -Wl,--wrap=_ZN10tft_logger5printERK6String
EOF

"${PIO_BIN}" run -d "${FW_ROOT}" -c "${TMP_INI}" -e m5stack-cardputer-qemu

if [[ -f "${FW_ROOT}/Bruce-m5stack-cardputer-qemu.bin" ]]; then
    mv -f "${FW_ROOT}/Bruce-m5stack-cardputer-qemu.bin" "${OUT_DIR}/Bruce-m5stack-cardputer-qemu.bin"
fi
cp -f "${PIO_QEMU_BUILD_DIR}/m5stack-cardputer-qemu/firmware.elf" "${OUT_DIR}/firmware.elf"
cp -f "${PIO_QEMU_BUILD_DIR}/m5stack-cardputer-qemu/firmware.bin" "${OUT_DIR}/firmware.bin"
rm -f "${TMP_INI}"

echo "Built out-of-tree QEMU bridge image -> ${OUT_DIR}/Bruce-m5stack-cardputer-qemu.bin"
