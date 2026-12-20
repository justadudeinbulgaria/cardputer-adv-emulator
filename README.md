# Cardputer ADV Dual-Tier Hardware Emulator & Web Workbench

Standalone hardware emulator, interactive **Option A Dual-Mode Hardware Workbench UI** (`cardputer-emu ui`), and **Client-Side WebAssembly Browser Emulator** for the **M5Stack Cardputer ADV** (`ESP32-S3` QFN56, 8 MB Flash, 0 MB PSRAM, `ST7789V2` 240×135 RGB565 TFT, `TCA8418` I2C 4×14 keyboard matrix, `ES8311` I2C/I2S audio codec, SPI MicroSD).

- **Live Browser Emulator (GitHub Pages):** <https://justadudeinbulgaria.github.io/cardputer-adv-emulator/>
- **Companion Pure Hardware Firmware Repo:** [`justadudeinbulgaria/brucemod-cardputer-adv`](https://github.com/justadudeinbulgaria/brucemod-cardputer-adv)

---

## Strict Hardware `.bin` vs. Quick Browser Preview Split

The Workbench enforces an explicit, high-contrast boundary between real ESP32-S3 hardware `.bin` emulation and the convenient 60 FPS browser preview so the two are never conflated:

| Mode | Engine (Local / Browser) | What It Executes | Best For |
| --- | --- | --- | --- |
| **1. ESP32-S3 Hardware `.bin` Emulator** *(Amber Hardware Badge)* | Local patched `qemu-system-xtensa` (`-machine esp32s3 -m 0`) via `cardputer-emu ui`, **or** 100% client-side `qemu-system-xtensa.wasm` (`11 MB`, Xtensa LX7 TCG interpreter + `coi-serviceworker.js`) | Unmodified compiled ESP32-S3 Xtensa `.bin` flash images (merged `0x0` or app-only `0x10000` auto-wrapped to 8 MB) + raw FAT32 `.img` MicroSD volumes | Booting real custom `.bin` builds, verifying ROM DIO/QIO headers (`0x0002`), partition tables, SPI2 `ST7789V2`, I2C `TCA8418`/`ES8311`, and SPI SD block I/O |
| **2. Quick Browser Preview (60 FPS WASM)** *(Cyan Preview Badge)* | Client-side `brucemod.wasm` (`3.5 MB`, Emscripten Asyncify + cooperative `<emscripten/fiber.h>` FreeRTOS tasks — **zero** `SharedArrayBuffer` required) | Compiled C++-to-WebAssembly preview port of BruceMod with in-browser virtual `/bruce/` SD card (`MEMFS`) | Instant 60 FPS menu exploration, `SD Manager`, `Notes`, `Hex Viewer`, `.pcap` -> `.hc22000` export, `mquickjs` scripts, and `.bmp`/`.png` screen previewing |

> **Guardrail:** Dropping a `.bin` file while in *Quick Browser Preview* mode never pretends to run it inside `brucemod.wasm` — it immediately prompts to switch to **ESP32-S3 Hardware `.bin` Mode** and boots the binary on the Xtensa SoC emulator.

---

## Architecture & Repository Layout

```text
cardputer-adv-emulator/
├── bin/cardputer-emu            # CLI (`start`, `ui`, `screen`, `key`, `type`, `serial`, `inject`, `stop`)
├── common/                      # Pure C17 peripheral models shared across QEMU, Native & WASM
│   ├── cardputer_shm.h          # 240x135 RGB565 framebuffer, key/serial/radio rings, telemetry
│   ├── st7789_model.{h,c}       # ST7789V2 CASET/RASET/RAMWR/MADCTL 240x135 RGB565 display state machine
│   ├── tca8418_model.{h,c}      # TCA8418 I2C 0x34 10-event FIFO, KE_OVERFLOW & GPIO 11 active-low IRQ
│   └── es8311_model.{h,c}       # ES8311 I2C 0x18 speaker/mic register state machine
├── qemu/                        # Patched Espressif QEMU 9.2.2 (`esp32s3`) native host builder
├── qemu_bridge/                 # Out-of-tree MMIO virtual radio overlay builder (leaves firmware repo clean)
├── native/                      # Out-of-tree macOS/Linux ASan + UBSan CMake harness
├── wasm_hw/                     # Patched Espressif QEMU 9.2.2 -> `qemu-system-xtensa.wasm` cross-builder
├── wasm_preview/                # BruceMod -> 60 FPS `brucemod.wasm` Emscripten fiber cross-builder
├── web/                         # Zero-build ES-module Option A Dual-Mode Workbench UI + WASM bundles
├── python/cardputer_emu/        # Daemon, CLI, stdlib HTTP + RFC 6455 WebSocket UI bridge, OCR & crash tools
└── tests/                       # 63 Python (`qemu`, `native`, `web_server`, headless Chrome WASM) + 6 Node suites
```

---

## Quick Start

### 1. Zero-Install Browser Emulator (Client-Side on Your PC)

Open **<https://justadudeinbulgaria.github.io/cardputer-adv-emulator/>** (or serve `web/` statically on localhost):

- Drag and drop **ESP32-S3 `.bin` firmware images** (merged `0x0` flash dumps or app-only `0x10000` binaries — automatically inspected for `esp_app_desc_t`, partition table, and QIO-at-`0x0` boot-loop headers, wrapped into 8 MB, and booted client-side in `qemu-system-xtensa.wasm`).
- Drag and drop **FAT32 `.img` MicroSD images** or loose `/bruce/*` files (`.js`, `.pcap`, `.ir`, `.sub`, `.txt`).
- Drag and drop **`.bmp`, `.png`, or `.jpg` images** to convert and render them at 240×135 RGB565 on the virtual ST7789V2 display (with 1-click `.png` / 24-bit `.bmp` export).

### 2. Local Native Workbench UI (`cardputer-emu ui`)

For ~25× faster native desktop QEMU execution (or ASan/UBSan `native` debugging) driving the exact same Option A Web Workbench over `ws://127.0.0.1:8765/ws`:

```bash
python3 -m venv .venv
.venv/bin/pip install -e .

# Build patched Espressif QEMU 9.2.2 (`esp32s3`) locally once:
bash qemu/build_qemu.sh

# Launch the interactive Option A Workbench UI against any ESP32-S3 Cardputer .bin:
./bin/cardputer-emu ui --backend qemu --firmware web/dist/Bruce-m5stack-cardputer.bin
```

### 3. Headless Agent & CI CLI (`cardputer-emu`)

```bash
./bin/cardputer-emu start --backend qemu --firmware web/dist/Bruce-m5stack-cardputer.bin
./bin/cardputer-emu wait-text "WiFi" --timeout-ms 15000
./bin/cardputer-emu key enter
./bin/cardputer-emu serial --send "sd info\n"
./bin/cardputer-emu serial --tail 20
./bin/cardputer-emu screen --png /tmp/cardputer_screen.png
./bin/cardputer-emu stop
```

---

## Rebuilding Out-of-Tree Native & WebAssembly Targets

Point `BRUCEMOD_FIRMWARE_DIR` at a local checkout of [`brucemod-cardputer-adv`](https://github.com/justadudeinbulgaria/brucemod-cardputer-adv) (defaults to `../brucemod-cardputer-adv`):

```bash
export BRUCEMOD_FIRMWARE_DIR=/path/to/brucemod-cardputer-adv

# 1. Native ASan/UBSan harness & unit tests
cmake -S native -B build/native -DBRUCEMOD_FIRMWARE_DIR="$BRUCEMOD_FIRMWARE_DIR"
cmake --build build/native -j4
./build/native/native_hal_tests

# 2. Out-of-tree QEMU virtual-radio test image (zero modifications to firmware repo)
bash qemu_bridge/build_qemu_firmware.sh

# 3. 60 FPS Quick Browser Preview WASM bundle (web/dist/brucemod.{js,wasm})
bash wasm_preview/build_wasm_preview.sh

# 4. Client-side ESP32-S3 QEMU Xtensa WASM bundle (web/dist/qemu-system-xtensa.{js,wasm})
bash wasm_hw/build_wasm_qemu.sh
```

---

## Running the Automated Test Suite

```bash
node --test tests/test_web_image_tools.mjs
.venv/bin/pytest tests/ -v --tb=short
```
