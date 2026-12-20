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

if [[ -f "${EMU_ROOT}/build/emsdk/emsdk_env.sh" ]]; then
    export EMSDK_QUIET=1
    # shellcheck disable=SC1091
    source "${EMU_ROOT}/build/emsdk/emsdk_env.sh"
fi

PIO_VENV="${EMU_ROOT}/.venv"
export PATH="${PIO_VENV}/bin:/opt/homebrew/bin:${PATH}"

DIST_DIR="${EMU_ROOT}/web/dist"
mkdir -p "${DIST_DIR}/esp32s3-rom"

# Stage default BruceMod hardware .bin and ESP32-S3 ROM into web/dist/
if [[ -f "${FW_ROOT}/Bruce-m5stack-cardputer.bin" ]]; then
    cp -f "${FW_ROOT}/Bruce-m5stack-cardputer.bin" "${DIST_DIR}/Bruce-m5stack-cardputer.bin"
fi
if [[ -f "${EMU_ROOT}/build/qemu-src/pc-bios/esp32s3_rev0_rom.bin" ]]; then
    cp -f "${EMU_ROOT}/build/qemu-src/pc-bios/esp32s3_rev0_rom.bin" "${DIST_DIR}/esp32s3-rom/esp32s3_rev0_rom.bin"
fi

SYSROOT="${EMU_ROOT}/build/wasm-sysroot"
DEPS_SRC="${EMU_ROOT}/build/wasm-deps-src"
mkdir -p "${SYSROOT}/include" "${SYSROOT}/lib/pkgconfig" "${DEPS_SRC}"

# 1. Build Emscripten pthreads zlib into wasm-sysroot
if [[ ! -f "${SYSROOT}/lib/pkgconfig/zlib.pc" ]]; then
    echo "=== [1/4] Preparing Emscripten pthreads zlib in ${SYSROOT} ==="
    TMP_Z="${DEPS_SRC}/z_probe.c"
    echo '#include <zlib.h>' > "${TMP_Z}"
    echo 'int z_dummy(void) { return zlibVersion() != 0; }' >> "${TMP_Z}"
    emcc -O2 -pthread --use-port=zlib -c "${TMP_Z}" -o "${DEPS_SRC}/z_probe.o"
    EM_CACHE="$(em-config CACHE)"
    Z_INC="$(find "${EM_CACHE}" -name zlib.h | head -n 1)"
    Z_LIB="$(find "${EM_CACHE}" -name 'libz*.a' | head -n 1)"
    cp -f "${Z_INC}" "$(dirname "${Z_INC}")/zconf.h" "${SYSROOT}/include/"
    cp -f "${Z_LIB}" "${SYSROOT}/lib/libz.a"
    cat > "${SYSROOT}/lib/pkgconfig/zlib.pc" <<EOF
prefix=${SYSROOT}
exec_prefix=\${prefix}
libdir=\${prefix}/lib
includedir=\${prefix}/include

Name: zlib
Description: zlib compression library (wasm32-emscripten)
Version: 1.3.1
Libs: -L\${libdir} -lz
Cflags: -I\${includedir}
EOF
fi

copy_if_changed() {
    if [[ ! -f "$2" ]] || ! cmp -s "$1" "$2"; then
        cp -f "$1" "$2"
    fi
}

# 2. Build self-contained portable libgcrypt shim for ESP32-S3 AES/XTS/RSA/DS
if [[ ! -f "${SYSROOT}/lib/libgcrypt.a" ]] || [[ "${SCRIPT_DIR}/gcrypt_wasm_shim.c" -nt "${SYSROOT}/lib/libgcrypt.a" ]] || [[ "${SCRIPT_DIR}/gcrypt_wasm_shim.h" -nt "${SYSROOT}/include/gcrypt.h" ]]; then
    echo "=== [2/4] Building portable libgcrypt WASM shim ==="
    copy_if_changed "${SCRIPT_DIR}/gcrypt_wasm_shim.h" "${SYSROOT}/include/gcrypt.h"
    emcc -O2 -pthread -c "${SCRIPT_DIR}/gcrypt_wasm_shim.c" -o "${DEPS_SRC}/gcrypt_wasm_shim.o"
    emar rcs "${SYSROOT}/lib/libgcrypt.a" "${DEPS_SRC}/gcrypt_wasm_shim.o"
    cat > "${SYSROOT}/lib/pkgconfig/libgcrypt.pc" <<EOF
prefix=${SYSROOT}
exec_prefix=\${prefix}
libdir=\${prefix}/lib
includedir=\${prefix}/include

Name: libgcrypt
Description: Minimal ESP32-S3 AES/RSA libgcrypt shim for QEMU WASM
Version: 1.10.0
Libs: -L\${libdir} -lgcrypt
Cflags: -I\${includedir}
EOF
fi

# 2b. Build pure-C wasm32 Basic-C-ABI libffi dispatcher for QEMU TCG Interpreter (TCI)
mkdir -p "${SYSROOT}/include/glib-2.0"
copy_if_changed "${SCRIPT_DIR}/gmodule_wasm_shim.h" "${SYSROOT}/include/glib-2.0/gmodule.h"
if [[ ! -f "${SYSROOT}/lib/libffi.a" ]] || [[ "${SCRIPT_DIR}/gen_ffi_wasm_shim.py" -nt "${SYSROOT}/lib/libffi.a" ]] || [[ "${SCRIPT_DIR}/ffi_wasm_shim.h" -nt "${SYSROOT}/include/ffi.h" ]]; then
    echo "=== [2b/4] Building pure-C wasm32 libffi TCI dispatcher ==="
    copy_if_changed "${SCRIPT_DIR}/ffi_wasm_shim.h" "${SYSROOT}/include/ffi.h"
    python3 "${SCRIPT_DIR}/gen_ffi_wasm_shim.py" "${DEPS_SRC}/ffi_wasm_shim.c"
    emcc -O2 -pthread -I"${SYSROOT}/include" -c "${DEPS_SRC}/ffi_wasm_shim.c" -o "${DEPS_SRC}/ffi_wasm_shim.o"
    emar rcs "${SYSROOT}/lib/libffi.a" "${DEPS_SRC}/ffi_wasm_shim.o"
    cat > "${SYSROOT}/lib/pkgconfig/libffi.pc" <<EOF
prefix=${SYSROOT}
exec_prefix=\${prefix}
libdir=\${prefix}/lib
includedir=\${prefix}/include

Name: libffi
Description: Pure-C wasm32 Basic-C-ABI libffi dispatcher for QEMU TCI
Version: 3.4.6
Libs: -L\${libdir} -lffi
Cflags: -I\${includedir}
EOF
fi

# 3. Cross-compile static glib-2.0 (2.80.5) for wasm32-emscripten (-pthread)
if [[ ! -f "${SYSROOT}/lib/pkgconfig/glib-2.0.pc" ]]; then
    echo "=== [3/4] Cross-compiling static glib-2.0 (2.80.5) for wasm32-emscripten ==="
    GLIB_VER="2.80.5"
    GLIB_TAR="${DEPS_SRC}/glib-${GLIB_VER}.tar.xz"
    GLIB_SRC="${DEPS_SRC}/glib-${GLIB_VER}"
    GLIB_BLD="${DEPS_SRC}/glib-build"
    if [[ ! -f "${GLIB_TAR}" ]]; then
        curl -fL "https://download.gnome.org/sources/glib/2.80/glib-${GLIB_VER}.tar.xz" -o "${GLIB_TAR}"
    fi
    if [[ ! -f "${GLIB_BLD}/build.ninja" ]]; then
        rm -rf "${GLIB_SRC}" "${GLIB_BLD}"
        tar -xf "${GLIB_TAR}" -C "${DEPS_SRC}"

        # Strip unused gobject/gio/girepository/libffi subtrees so glib-2.0 cross-compiles cleanly for wasm32-emscripten
        python3 - "${GLIB_SRC}/meson.build" <<'GLIB_PY'
import sys
from pathlib import Path
p = Path(sys.argv[1])
txt = p.read_text(encoding="utf-8")
txt = txt.replace("libffi_dep = dependency('libffi', version : '>= 3.0.0')", "libffi_dep = []")
for sub in ("gobject", "gthread", "gmodule", "gio", "girepository", "fuzzing", "tests", "docs/reference"):
    txt = txt.replace(f"subdir('{sub}')", f"# subdir('{sub}')")
p.write_text(txt, encoding="utf-8")
GLIB_PY

        CROSS_FILE="${DEPS_SRC}/meson-emscripten.ini"
        cat > "${CROSS_FILE}" <<EOF
[binaries]
c = 'emcc'
cpp = 'em++'
ar = 'emar'
ranlib = 'emranlib'
strip = 'emstrip'
pkgconfig = 'pkg-config'
pkg-config = 'pkg-config'

[built-in options]
c_args = ['-O2', '-pthread', '-Wno-incompatible-function-pointer-types', '-Wno-incompatible-pointer-types', '-Wno-int-conversion', '-Wno-counter-extension']
cpp_args = ['-O2', '-pthread', '-Wno-counter-extension']
c_link_args = ['-O2', '-pthread']
cpp_link_args = ['-O2', '-pthread']

[properties]
needs_exe_wrapper = true
growing_stack = false
have_c99_vsnprintf = true
have_c99_snprintf = true
have_unix98_printf = true

[host_machine]
system = 'emscripten'
cpu_family = 'wasm32'
cpu = 'wasm32'
endian = 'little'
EOF

        PKG_CONFIG_LIBDIR="${SYSROOT}/lib/pkgconfig" \
        PKG_CONFIG_PATH="${SYSROOT}/lib/pkgconfig" \
        meson setup "${GLIB_BLD}" "${GLIB_SRC}" \
            --cross-file="${CROSS_FILE}" \
            --prefix="${SYSROOT}" \
            --default-library=static \
            --force-fallback-for=pcre2 \
            -Dtests=false \
            -Dglib_debug=disabled \
            -Dglib_assert=false \
            -Dglib_checks=false \
            -Dlibmount=disabled \
            -Dselinux=disabled \
            -Dsysprof=disabled \
            -Dxattr=false \
            -Dnls=disabled \
            -Dintrospection=disabled \
            -Ddtrace=false \
            -Dsystemtap=false \
            -Dbsymbolic_functions=false
    fi

    # Build ONLY libglib-2.0.a + libpcre2-8.a
    PCRE_TARGET="$(grep -oE 'subprojects/pcre2-[^:]+/libpcre2-8\.a' "${GLIB_BLD}/build.ninja" | head -n 1)"
    ninja -C "${GLIB_BLD}" glib/libglib-2.0.a "${PCRE_TARGET}"
    cp -f "${GLIB_BLD}/glib/libglib-2.0.a" "${SYSROOT}/lib/"
    cp -f "${GLIB_BLD}"/subprojects/pcre2-*/libpcre2-8.a "${SYSROOT}/lib/"
    EXTRA_GLIB_LIBS="-lglib-2.0 -lpcre2-8"
    if compgen -G "${GLIB_BLD}/subprojects/proxy-libintl/libintl.a" > /dev/null; then
        cp -f "${GLIB_BLD}"/subprojects/proxy-libintl/libintl.a "${SYSROOT}/lib/"
        EXTRA_GLIB_LIBS="${EXTRA_GLIB_LIBS} -lintl"
    fi
    if [[ -f "${GLIB_BLD}/glib/libcharset/libcharset.a" ]]; then
        cp -f "${GLIB_BLD}/glib/libcharset/libcharset.a" "${SYSROOT}/lib/"
        EXTRA_GLIB_LIBS="${EXTRA_GLIB_LIBS} -lcharset"
    fi
    if [[ -f "${GLIB_BLD}/glib/gnulib/libgnulib.a" ]]; then
        cp -f "${GLIB_BLD}/glib/gnulib/libgnulib.a" "${SYSROOT}/lib/"
        EXTRA_GLIB_LIBS="${EXTRA_GLIB_LIBS} -lgnulib"
    fi
    mkdir -p "${SYSROOT}/include/glib-2.0/glib/deprecated" "${SYSROOT}/lib/glib-2.0/include"
    cp -rf "${GLIB_SRC}/glib/"*.h "${SYSROOT}/include/glib-2.0/"
    cp -rf "${GLIB_SRC}/glib/"*.h "${SYSROOT}/include/glib-2.0/glib/"
    cp -rf "${GLIB_SRC}/glib/deprecated/"*.h "${SYSROOT}/include/glib-2.0/glib/deprecated/"
    cp -f "${GLIB_BLD}/glib/glibconfig.h" "${SYSROOT}/lib/glib-2.0/include/glibconfig.h"
    for gen_h in gversionmacros.h glib-visibility.h; do
        if [[ -f "${GLIB_BLD}/glib/${gen_h}" ]]; then
            cp -f "${GLIB_BLD}/glib/${gen_h}" "${SYSROOT}/include/glib-2.0/glib/${gen_h}"
            cp -f "${GLIB_BLD}/glib/${gen_h}" "${SYSROOT}/include/glib-2.0/${gen_h}"
        fi
    done
    cat > "${SYSROOT}/lib/pkgconfig/glib-2.0.pc" <<EOF
prefix=${SYSROOT}
exec_prefix=\${prefix}
libdir=\${prefix}/lib
includedir=\${prefix}/include

Name: GLib
Description: C Utility Library (static wasm32-emscripten)
Version: ${GLIB_VER}
Libs: -L\${libdir} ${EXTRA_GLIB_LIBS} -pthread
Cflags: -I\${includedir}/glib-2.0 -I\${libdir}/glib-2.0/include -DGLIB_STATIC_COMPILATION -pthread
EOF
fi

# 4. Prepare isolated QEMU 9.2.2 WASM source & build tree (leaving native build/qemu untouched!)
echo "=== [4/4] Building patched Espressif QEMU 9.2.2 (xtensa-softmmu esp32s3) to WebAssembly ==="
QSRC_ORIG="${EMU_ROOT}/build/qemu-src"
QSRC_WASM="${EMU_ROOT}/build/qemu-src-wasm"
QBLD_WASM="${EMU_ROOT}/build/qemu-wasm"

if [[ ! -d "${QSRC_WASM}" ]]; then
    cp -a "${QSRC_ORIG}" "${QSRC_WASM}"
fi

# Overlay latest Cardputer ADV peripheral models & WASM fiber coroutine backend (only if changed)
copy_if_changed "${EMU_ROOT}/qemu/hw/esp32s3_cardputer_adv.c" "${QSRC_WASM}/hw/xtensa/esp32s3_cardputer_adv.c"
copy_if_changed "${EMU_ROOT}/common/cardputer_shm.h"          "${QSRC_WASM}/hw/xtensa/cardputer_shm.h"
copy_if_changed "${EMU_ROOT}/common/tca8418_model.h"          "${QSRC_WASM}/hw/xtensa/tca8418_model.h"
copy_if_changed "${EMU_ROOT}/common/tca8418_model.c"          "${QSRC_WASM}/hw/xtensa/tca8418_model.c"
copy_if_changed "${EMU_ROOT}/common/es8311_model.h"           "${QSRC_WASM}/hw/xtensa/es8311_model.h"
copy_if_changed "${EMU_ROOT}/common/es8311_model.c"           "${QSRC_WASM}/hw/xtensa/es8311_model.c"
copy_if_changed "${EMU_ROOT}/common/st7789_model.h"           "${QSRC_WASM}/hw/xtensa/st7789_model.h"
copy_if_changed "${EMU_ROOT}/common/st7789_model.c"           "${QSRC_WASM}/hw/xtensa/st7789_model.c"
copy_if_changed "${SCRIPT_DIR}/coroutine-wasm.c"              "${QSRC_WASM}/util/coroutine-wasm.c"

python3 - "${QSRC_WASM}" <<'PYEOF'
import sys
from pathlib import Path

qsrc = Path(sys.argv[1])

# A. configure: recognize __EMSCRIPTEN__ and __wasm32__
cfg_path = qsrc / "configure"
cfg = cfg_path.read_text(encoding="utf-8")
if "__EMSCRIPTEN__" not in cfg:
    cfg = cfg.replace(
        "elif check_define __APPLE__; then\n  host_os=darwin",
        "elif check_define __EMSCRIPTEN__; then\n  host_os=emscripten\nelif check_define __APPLE__; then\n  host_os=darwin",
    )
    cfg = cfg.replace(
        "elif check_define __aarch64__ ; then\n  cpu=\"aarch64\"",
        "elif check_define __wasm32__ ; then\n  cpu=\"wasm32\"\nelif check_define __aarch64__ ; then\n  cpu=\"aarch64\"",
    )
    cfg_path.write_text(cfg, encoding="utf-8")

# B. meson_options.txt: add 'wasm' coroutine_backend option
mopt_path = qsrc / "meson_options.txt"
mopt = mopt_path.read_text(encoding="utf-8")
if "'wasm'" not in mopt:
    mopt = mopt.replace(
        "choices: ['auto', 'sigaltstack', 'ucontext', 'windows']",
        "choices: ['auto', 'sigaltstack', 'ucontext', 'windows', 'wasm']",
    )
    mopt_path.write_text(mopt, encoding="utf-8")

# C. meson.build & crypto/meson.build: add 'emscripten' to supported_oses, allow
#    compiler.get_id() == 'emscripten', select 'wasm' coroutine backend, and scope
#    the minimal libgcrypt shim strictly to hw/misc/esp32s3_* while keeping QEMU's
#    generic crypto/ subsystem on its self-contained builtin/glib backends.
mb_path = qsrc / "meson.build"
mb = mb_path.read_text(encoding="utf-8")
if "'emscripten'" not in mb:
    mb = mb.replace(
        "supported_oses = ['windows', 'freebsd', 'netbsd', 'openbsd', 'darwin', 'sunos', 'linux']",
        "supported_oses = ['windows', 'freebsd', 'netbsd', 'openbsd', 'darwin', 'sunos', 'linux', 'emscripten']",
    )
    mb = mb.replace(
        "if compiler.get_id() == 'gcc' and compiler.version().version_compare('>=7.4')",
        "if compiler.get_id() == 'emscripten'\n    # ok\n  elif compiler.get_id() == 'gcc' and compiler.version().version_compare('>=7.4')",
    )
    mb = mb.replace(
        "if host_os == 'windows'\n  supported_backends += ['windows']",
        "if host_os == 'emscripten'\n  supported_backends += ['wasm']\nelif host_os == 'windows'\n  supported_backends += ['windows']",
    )
if "if gcrypt.found() and get_option('prefer_static') and host_os != 'emscripten'" not in mb:
    mb = mb.replace(
        "if gcrypt.found() and get_option('prefer_static')",
        "if gcrypt.found() and get_option('prefer_static') and host_os != 'emscripten'",
    )
    mb = mb.replace(
        "config_host_data.set('CONFIG_GCRYPT', gcrypt.found())",
        "config_host_data.set('CONFIG_GCRYPT', gcrypt.found() and host_os != 'emscripten')",
    )
mb_path.write_text(mb, encoding="utf-8")

cmb_path = qsrc / "crypto" / "meson.build"
cmb = cmb_path.read_text(encoding="utf-8")
if "host_os != 'emscripten'" not in cmb:
    cmb = cmb.replace("elif gcrypt.found()", "elif gcrypt.found() and host_os != 'emscripten'")
    cmb = cmb.replace("if gcrypt.found()", "if gcrypt.found() and host_os != 'emscripten'")
    cmb_path.write_text(cmb, encoding="utf-8")

# D. util/cacheflush.c: WebAssembly has no host I-cache (__builtin___clear_cache unsupported on wasm)
cf_path = qsrc / "util" / "cacheflush.c"
cf = cf_path.read_text(encoding="utf-8")
if "__EMSCRIPTEN__" not in cf:
    cf = cf.replace(
        "#elif defined(__sparc__)",
        "#elif defined(__EMSCRIPTEN__) || defined(__wasm__)\nvoid flush_idcache_range(uintptr_t rx, uintptr_t rw, size_t len)\n{\n    (void)rx;\n    (void)rw;\n    (void)len;\n}\n#elif defined(__sparc__)",
    )
    cf_path.write_text(cf, encoding="utf-8")

# E. util/memalign.c: Emscripten libc provides posix_memalign in <stdlib.h>
ma_path = qsrc / "util" / "memalign.c"
ma = ma_path.read_text(encoding="utf-8")
if "defined(__EMSCRIPTEN__)" not in ma:
    ma = ma.replace(
        "#if defined(CONFIG_POSIX_MEMALIGN)",
        "#if defined(CONFIG_POSIX_MEMALIGN) || defined(__EMSCRIPTEN__)",
    )
    ma_path.write_text(ma, encoding="utf-8")

# F. block/file-posix.c: include <sys/ioctl.h> on Emscripten and avoid static copy_file_range name clash
fp_path = qsrc / "block" / "file-posix.c"
fp = fp_path.read_text(encoding="utf-8")
if "qemu_fallback_copy_file_range" not in fp:
    fp = fp.replace(
        "#if defined(__APPLE__) && (__MACH__)",
        "#if defined(__EMSCRIPTEN__)\n#include <sys/ioctl.h>\n#endif\n#if defined(__APPLE__) && (__MACH__)",
    )
    fp = fp.replace(
        "#ifndef HAVE_COPY_FILE_RANGE\nstatic off_t copy_file_range(",
        "#ifndef HAVE_COPY_FILE_RANGE\n#define copy_file_range qemu_fallback_copy_file_range\nstatic off_t copy_file_range(",
    )
    fp_path.write_text(fp, encoding="utf-8")

# G. util/mmap-alloc.c: Emscripten syscall_mmap2 rejects MAP_FIXED; use aligned heap + pread on WASM
mma_path = qsrc / "util" / "mmap-alloc.c"
mma = mma_path.read_text(encoding="utf-8")
if "CARDPUTER_WASM_RAM_MMAP" not in mma:
    mma = mma.replace(
        '#include "qemu/error-report.h"',
        '#include "qemu/error-report.h"\n#include "qemu/memalign.h"',
    )
    mma = mma.replace(
        "void *qemu_ram_mmap(int fd,\n                    size_t size,\n                    size_t align,\n                    uint32_t qemu_map_flags,\n                    off_t map_offset)\n{",
        "void *qemu_ram_mmap(int fd,\n                    size_t size,\n                    size_t align,\n                    uint32_t qemu_map_flags,\n                    off_t map_offset)\n{\n#ifdef __EMSCRIPTEN__\n    /* CARDPUTER_WASM_RAM_MMAP */\n    (void)qemu_map_flags;\n    void *wasm_ptr = qemu_try_memalign(align ? align : 4096, size);\n    if (!wasm_ptr) {\n        return MAP_FAILED;\n    }\n    memset(wasm_ptr, 0, size);\n    if (fd >= 0) {\n        (void)pread(fd, wasm_ptr, size, map_offset);\n    }\n    return wasm_ptr;\n#endif",
    )
    mma = mma.replace(
        "void qemu_ram_munmap(int fd, void *ptr, size_t size)\n{",
        "void qemu_ram_munmap(int fd, void *ptr, size_t size)\n{\n#ifdef __EMSCRIPTEN__\n    (void)fd;\n    (void)size;\n    if (ptr && ptr != MAP_FAILED) {\n        qemu_vfree(ptr);\n    }\n    return;\n#endif",
    )
    mma_path.write_text(mma, encoding="utf-8")

# H. hw/misc/esp_sha.c: sha224/256/512_compress return int whereas hash_compress returns void
#    (traps WebAssembly strict call_indirect signature check when ESP32-S3 ROM hashes bootloader!)
sha_path = qsrc / "hw" / "misc" / "esp_sha.c"
sha = sha_path.read_text(encoding="utf-8")
if "wasm_sha256_compress" not in sha:
    wrappers = """
static void wasm_sha1_init(void *c) { sha1_init((struct sha1_state *)c); }
static void wasm_sha224_init(void *c) { sha224_init((struct sha256_state *)c); }
static void wasm_sha256_init(void *c) { sha256_init((struct sha256_state *)c); }
static void wasm_sha384_init(void *c) { sha384_init((struct sha512_state *)c); }
static void wasm_sha512_init(void *c) { sha512_init((struct sha512_state *)c); }
static void wasm_sha512_224_init(void *c) { sha512_224_init((struct sha512_state *)c); }
static void wasm_sha512_256_init(void *c) { sha512_256_init((struct sha512_state *)c); }
static void wasm_sha512_t_init(void *c) { sha512_t_init((struct sha512_state *)c); }
static void wasm_sha1_compress(void *c, const uint8_t *b) { sha1_compress(((struct sha1_state *)c)->state, b); }
static void wasm_sha224_compress(void *c, const uint8_t *b) { (void)sha224_compress((struct sha256_state *)c, (unsigned char *)b); }
static void wasm_sha256_compress(void *c, const uint8_t *b) { (void)sha256_compress((struct sha256_state *)c, (unsigned char *)b); }
static void wasm_sha512_compress(void *c, const uint8_t *b) { (void)sha512_compress((struct sha512_state *)c, (unsigned char *)b); }
"""
    sha = sha.replace("static ESPHashAlg esp_sha_algs[] = {", wrappers + "\nstatic ESPHashAlg esp_sha_algs[] = {")
    for fn in ("sha1_init", "sha224_init", "sha256_init", "sha384_init", "sha512_init", "sha512_224_init", "sha512_256_init", "sha512_t_init"):
        sha = sha.replace(f"(hash_init) {fn}", f"wasm_{fn}")
    for fn in ("sha1_compress", "sha224_compress", "sha256_compress", "sha512_compress"):
        sha = sha.replace(f"(hash_compress) {fn}", f"wasm_{fn}")
    sha_path.write_text(sha, encoding="utf-8")
PYEOF

# Create a wrapper pkg-config that searches ONLY wasm-sysroot
WASM_PC="${DEPS_SRC}/wasm-pkg-config"
cat > "${WASM_PC}" <<EOF
#!/usr/bin/env bash
export PKG_CONFIG_LIBDIR="${SYSROOT}/lib/pkgconfig"
export PKG_CONFIG_PATH="${SYSROOT}/lib/pkgconfig"
exec /opt/homebrew/bin/pkg-config --static "\$@"
EOF
chmod +x "${WASM_PC}"

WASM_LINK_FLAGS="-O2 -pthread --profiling-funcs -sPROXY_TO_PTHREAD=1 -sASYNCIFY=1 -sASYNCIFY_STACK_SIZE=131072 -sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=268435456 -sMAXIMUM_MEMORY=1073741824 -sSTACK_SIZE=2097152 -sPTHREAD_POOL_SIZE=4 -sFORCE_FILESYSTEM=1 -sEXIT_RUNTIME=0 -sMODULARIZE=1 -sEXPORT_ES6=1 -sEXPORT_NAME=createQemuXtensa -sEXPORTED_FUNCTIONS=_main,_malloc,_free,_cardputer_qemu_fb_ptr,_cardputer_qemu_frame_seq,_cardputer_qemu_flags,_cardputer_qemu_battery_mv,_cardputer_qemu_push_key,_cardputer_qemu_set_g0,_cardputer_qemu_set_battery_mv,_cardputer_qemu_serial_rx,_cardputer_qemu_serial_tx_drain -sEXPORTED_RUNTIME_METHODS=callMain,FS,HEAPU8,HEAPU16,UTF8ToString"

if [[ ! -f "${QBLD_WASM}/build.ninja" ]]; then
    rm -rf "${QBLD_WASM}"
    mkdir -p "${QBLD_WASM}"
    (
        cd "${QBLD_WASM}"
        PKG_CONFIG="${WASM_PC}" \
        PKG_CONFIG_LIBDIR="${SYSROOT}/lib/pkgconfig" \
        "${QSRC_WASM}/configure" \
            --python="${PIO_VENV}/bin/python" \
            --cross-prefix=em \
            --cc=emcc \
            --cxx=em++ \
            --host-cc=clang \
            --cpu=wasm32 \
            --static \
            --disable-pie \
            --target-list=xtensa-softmmu \
            --enable-tcg-interpreter \
            --without-default-features \
            --enable-system \
            --enable-gcrypt \
            --disable-pixman \
            --disable-docs \
            --disable-tools \
            --disable-guest-agent \
            --disable-plugins \
            --disable-werror \
            --audio-drv-list= \
            --extra-cflags="-O2 -pthread -D_GNU_SOURCE -Wno-incompatible-function-pointer-types -Wno-incompatible-pointer-types -Wno-int-conversion -Wno-counter-extension" \
            --extra-ldflags="${WASM_LINK_FLAGS}"
    )
fi

ninja -C "${QBLD_WASM}" qemu-system-xtensa.js
cp -f "${QBLD_WASM}/qemu-system-xtensa.js" "${DIST_DIR}/qemu-system-xtensa.js"
cp -f "${QBLD_WASM}/qemu-system-xtensa.wasm" "${DIST_DIR}/qemu-system-xtensa.wasm"
for extra_js in "${QBLD_WASM}"/qemu-system-xtensa*.worker.js "${QBLD_WASM}"/qemu-system-xtensa*.aw.js; do
    if [[ -f "${extra_js}" ]]; then
        cp -f "${extra_js}" "${DIST_DIR}/$(basename "${extra_js}")"
    fi
done

ls -lh "${DIST_DIR}/qemu-system-xtensa."* "${DIST_DIR}/Bruce-m5stack-cardputer.bin" "${DIST_DIR}/esp32s3-rom/esp32s3_rev0_rom.bin"
