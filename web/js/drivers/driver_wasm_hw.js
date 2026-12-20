/**
 * Client-Side ESP32-S3 Hardware .bin Driver (`qemu-xtensa.wasm`).
 * Boots real compiled ESP32-S3 `.bin` flash images + FAT32 `.img` SD volumes in the browser.
 */

import { EmulatorDriver } from "./driver_base.js";
import { assembleFlash8Mb } from "../esp32_bin_inspector.js";
import { buildFat32Image } from "../fat32_image_builder.js";

export class WasmHwDriver extends EmulatorDriver {
  constructor(opts = {}) {
    super(opts);
    this.bootAssets = opts.bootAssets || {};
    this.worker = null;
    this.currentFlash8Mb = null;
    this.currentFlashName = "Bruce-m5stack-cardputer.bin";
    this.currentSdImg = null;
    this.stagedFiles = [];
  }

  async start() {
    await this.stop();

    if (!window.crossOriginIsolated) {
      if (typeof window.ensureCrossOriginIsolated === "function") {
        this.onStatus({
          driver: "qemu-xtensa.wasm",
          state: "isolating",
          detail: "Enabling SharedArrayBuffer via Service Worker (reloading)...",
        });
        await window.ensureCrossOriginIsolated("hw");
        return;
      }
      this.onStatus({
        driver: "qemu-xtensa.wasm",
        state: "error",
        detail: "SharedArrayBuffer requires HTTPS/localhost with COOP/COEP headers.",
      });
      return;
    }

    this.running = true;
    this.onStatus({
      driver: "qemu-xtensa.wasm",
      state: "ready",
      detail: "Hardware .bin Mode Ready — Drop any ESP32-S3 .bin or click 'Boot Default BruceMod .bin'",
    });
  }

  async stop() {
    this.running = false;
    if (this.worker) {
      this.worker.terminate();
      this.worker = null;
    }
  }

  async _spawnAndBoot() {
    if (this.worker) {
      this.worker.terminate();
      this.worker = null;
    }
    if (!this.currentFlash8Mb) return;

    if (!this.currentSdImg) {
      this.currentSdImg = buildFat32Image([], 64, "BRUCEMOD");
    }

    const workerUrl = new URL("./worker_wasm_hw.js", import.meta.url);
    this.worker = new Worker(workerUrl, { type: "module" });
    this.worker.addEventListener("message", (ev) => {
      const msg = ev.data || {};
      if (msg.type === "frame" && msg.buffer) {
        this.onFrame(new Uint16Array(msg.buffer), msg.seq);
      } else if (msg.type === "serial_tx" && msg.data) {
        this.onSerial(msg.data);
      } else if (msg.type === "telemetry" && msg.tele) {
        this.onTelemetry(msg.tele);
      } else if (msg.type === "status") {
        this.onStatus(msg);
      }
    });
    this.worker.addEventListener("error", (err) => {
      this.onStatus({
        driver: "qemu-xtensa.wasm",
        state: "error",
        detail: `Worker error: ${err.message || "failed starting qemu-system-xtensa.wasm"}`,
      });
    });

    const flashCopy = this.currentFlash8Mb.slice();
    const sdCopy = this.currentSdImg.slice();
    this.worker.postMessage(
      {
        type: "boot",
        name: this.currentFlashName,
        flashBuffer: flashCopy.buffer,
        sdBuffer: sdCopy.buffer,
      },
      [flashCopy.buffer, sdCopy.buffer]
    );
  }

  async reset() {
    if (this.currentFlash8Mb) {
      await this._spawnAndBoot();
    }
  }

  async loadFirmwareBin(flash8MbUint8, name = "firmware.bin") {
    this.currentFlash8Mb =
      flash8MbUint8.byteLength === 8 * 1024 * 1024
        ? flash8MbUint8
        : assembleFlash8Mb(flash8MbUint8, {
            bootloaderBin: this.bootAssets.bootloaderBin,
            partitionsBin: this.bootAssets.partitionsBin,
            fixQioBootTrap: true,
          });
    this.currentFlashName = name;
    await this._spawnAndBoot();
  }

  async loadSdImage(sdUint8) {
    this.currentSdImg = sdUint8;
    if (this.currentFlash8Mb) {
      await this._spawnAndBoot();
    }
  }

  async writeSdFile(path, uint8) {
    this.stagedFiles.push({ path, data: uint8 });
    this.currentSdImg = buildFat32Image(this.stagedFiles, 64, "BRUCEMOD");
    if (this.currentFlash8Mb) {
      await this._spawnAndBoot();
    }
  }

  pushKey(rawCode, pressed) {
    this.worker?.postMessage({ type: "key", raw: rawCode, pressed: Boolean(pressed) });
  }

  setG0(pressed) {
    this.worker?.postMessage({ type: "g0", pressed: Boolean(pressed) });
  }

  sendSerial(text) {
    this.worker?.postMessage({ type: "serial_rx", data: String(text) });
  }

  inject(kind, payload = {}) {
    if (kind === "battery") {
      this.worker?.postMessage({ type: "battery", mv: payload.mv ?? 4120 });
    }
  }
}
