#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
EMU_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

if [[ -n "${BRUCEMOD_FIRMWARE_DIR:-}" ]]; then
    FW_ROOT="$(cd "${BRUCEMOD_FIRMWARE_DIR}" && pwd)"
elif [[ -d "${EMU_ROOT}/../brucemod-alpha-main" ]]; then
    FW_ROOT="$(cd "${EMU_ROOT}/../brucemod-alpha-main" && pwd)"
else
    FW_ROOT="$(cd "${EMU_ROOT}/../brucemod-cardputer-adv" && pwd)"
fi

if ! command -v emcmake >/dev/null 2>&1; then
    if [[ -f "${EMU_ROOT}/build/emsdk/emsdk_env.sh" ]]; then
        export EMSDK_QUIET=1
        # shellcheck disable=SC1091
        source "${EMU_ROOT}/build/emsdk/emsdk_env.sh"
    fi
fi

export PATH="/opt/homebrew/bin:${PATH}"

BUILD_DIR="${EMU_ROOT}/build/wasm-preview"
MQJS32_DIR="${BUILD_DIR}/mqjs32"
mkdir -p "${MQJS32_DIR}" "${EMU_ROOT}/web/dist"

# 1. Build host mquickjs stdlib generator and emit 32-bit wasm32 ILP32 ROM headers
HOST_GEN="${BUILD_DIR}/mqjs_stdlib_gen_host"
MQJS_DIR="${FW_ROOT}/.pio/libdeps/m5stack-cardputer/mquickjs"
clang -O2 -Wno-unused-parameter \
    -I"${MQJS_DIR}" \
    "${FW_ROOT}/src/brucemod/modules/bjs_interpreter/mqjs_stdlib.c" \
    "${MQJS_DIR}/mquickjs_build.c" \
    -o "${HOST_GEN}"

cp -f "${FW_ROOT}/src/brucemod/modules/bjs_interpreter/interpreter.cpp" "${MQJS32_DIR}/interpreter32.cpp"
python3 - "${HOST_GEN}" "${MQJS32_DIR}" "${FW_ROOT}/src/brucemod/modules/bjs_interpreter" <<'PYEOF'
import subprocess, sys
gen, outdir, bjs = sys.argv[1:4]
incs = [
    "user_classes_js","audio_js","badusb_js","device_js","display_js","dialog_js",
    "globals_js","gpio_js","i2c_js","ir_js","keyboard_js","math_js","mic_js",
    "notification_js","runtime_js","serial_js","storage_js","subghz_js","wifi_js",
]
r1 = subprocess.check_output([gen, "-m32"], text=True)
with open(f"{outdir}/mqjs_stdlib.h", "w", encoding="utf-8") as f:
    f.write("".join(f'#include "{bjs}/{i}.h"\n' for i in incs) + "\n" + r1)
r2 = subprocess.check_output([gen, "-a", "-m32"], text=True)
with open(f"{outdir}/mquickjs_atom.h", "w", encoding="utf-8") as f:
    f.write(r2)
PYEOF

# 2. Build brucemod.js + brucemod.wasm via Emscripten CMake + Ninja
emcmake cmake -S "${SCRIPT_DIR}" -B "${BUILD_DIR}" -GNinja -DBRUCEMOD_FIRMWARE_DIR="${FW_ROOT}"
cmake --build "${BUILD_DIR}" -j4

cp -f "${BUILD_DIR}/brucemod.js" "${EMU_ROOT}/web/dist/brucemod.js"
cp -f "${BUILD_DIR}/brucemod.wasm" "${EMU_ROOT}/web/dist/brucemod.wasm"
ls -lh "${EMU_ROOT}/web/dist/brucemod.js" "${EMU_ROOT}/web/dist/brucemod.wasm"
