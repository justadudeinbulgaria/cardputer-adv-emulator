/**
 * Quick Browser Preview Driver (`brucemod.wasm` in a dedicated Web Worker).
 * Runs client-side at 60 FPS on any static browser host (GitHub Pages) without SharedArrayBuffer.
 */

import { EmulatorDriver } from "./driver_base.js";

function encodeWifiApPacket({ ssid = "TestAP", bssid = "3C:0F:02:11:22:33", ch = 6, rssi = -48, auth = 3 }) {
  const ssidBytes = new TextEncoder().encode(ssid).subarray(0, 32);
  const macParts = bssid.split(":").map((h) => parseInt(h, 16) || 0);
  const out = new Uint8Array(10 + ssidBytes.length);
  for (let i = 0; i < 6; i++) out[i] = macParts[i] || 0;
  out[6] = ch & 0xff;
  out[7] = Math.max(-127, Math.min(0, rssi)) & 0xff;
  out[8] = auth & 0xff;
  out[9] = ssidBytes.length;
  out.set(ssidBytes, 10);
  return out;
}

function encodeBleAdvPacket({ mac = "AA:BB:CC:11:22:33", name = "CardputerTag", rssi = -50 }) {
  const nameBytes = new TextEncoder().encode(name).subarray(0, 28);
  const macParts = mac.split(":").map((h) => parseInt(h, 16) || 0);
  const out = new Uint8Array(10 + nameBytes.length);
  for (let i = 0; i < 6; i++) out[i] = macParts[i] || 0;
  out[6] = Math.max(-127, Math.min(0, rssi)) & 0xff;
  out[7] = nameBytes.length;
  out[8] = 0;
  out[9] = 0;
  out.set(nameBytes, 10);
  return out;
}

export class WasmPreviewDriver extends EmulatorDriver {
  constructor(opts = {}) {
    super(opts);
    this.worker = null;
  }

  async start() {
    await this.stop();
    this.onStatus({
      driver: "brucemod.wasm",
      state: "loading",
      detail: "Loading 60 FPS WebAssembly Preview...",
    });

    const workerUrl = new URL("./worker_wasm_preview.js", import.meta.url);
    this.worker = new Worker(workerUrl, { type: "module" });
    this.running = true;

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
        driver: "brucemod.wasm",
        state: "error",
        detail: `Worker error: ${err.message || "failed loading brucemod.js"}`,
      });
    });
  }

  async stop() {
    this.running = false;
    if (this.worker) {
      this.worker.terminate();
      this.worker = null;
    }
  }

  async reset() {
    await this.start();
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
    if (!this.worker) return;
    if (kind === "battery") {
      this.worker.postMessage({ type: "battery", mv: payload.mv ?? 4120 });
      return;
    }
    if (kind === "wifi-ap") {
      const pkt = encodeWifiApPacket(payload);
      this.worker.postMessage({ type: "inject", kind: 0x01, payload: pkt });
      return;
    }
    if (kind === "ble-adv") {
      const pkt = encodeBleAdvPacket(payload);
      const burst = Math.max(1, Number(payload.burst || 1));
      for (let i = 0; i < burst; i++) {
        this.worker.postMessage({ type: "inject", kind: 0x10, payload: pkt });
      }
    }
  }

  async writeSdFile(path, uint8) {
    if (!this.worker) return;
    const copy = uint8.slice();
    this.worker.postMessage({ type: "sd_file", path, bytes: copy.buffer }, [copy.buffer]);
  }
}
