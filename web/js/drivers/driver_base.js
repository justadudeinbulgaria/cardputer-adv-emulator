/**
 * Shared base contract for all Cardputer ADV emulator drivers:
 *  - LocalWsDriver      (`cardputer-emu ui` -> native / qemu-system-xtensa)
 *  - WasmHwDriver       (`qemu-xtensa.wasm` -> client-side ESP32-S3 .bin hardware emulation)
 *  - WasmPreviewDriver  (`brucemod.wasm`    -> client-side 60 FPS ease-of-use preview)
 */
export class EmulatorDriver {
  constructor(callbacks = {}) {
    this.onFrame = callbacks.onFrame || (() => {});
    this.onSerial = callbacks.onSerial || (() => {});
    this.onTelemetry = callbacks.onTelemetry || (() => {});
    this.onStatus = callbacks.onStatus || (() => {});
    this.running = false;
  }

  async start(_opts = {}) {}
  async stop() {
    this.running = false;
  }
  async reset() {}
  pushKey(_rawCode, _pressed) {}
  setG0(_pressed) {}
  sendSerial(_text) {}
  inject(_kind, _payload) {}
  async loadFirmwareBin(_uint8, _name) {
    throw new Error("This driver does not load raw ESP32-S3 .bin flash images.");
  }
  async loadSdImage(_uint8, _name) {}
  async writeSdFile(_path, _uint8) {}
}
