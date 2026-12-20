/**
 * Local Daemon WebSocket Driver (`cardputer-emu ui` -> native / qemu-system-xtensa).
 * Streams 240x135 RGB565 frames over binary WebSocket and supports hot-loading custom .bin & SD .img files.
 */

import { EmulatorDriver } from "./driver_base.js";

export class LocalWsDriver extends EmulatorDriver {
  constructor(opts = {}) {
    super(opts);
    this.baseUrl = (opts.baseUrl || window.location.origin).replace(/\/$/, "");
    this.ws = null;
  }

  async start() {
    await this.stop();
    const wsUrl = this.baseUrl.replace(/^http/, "ws") + "/ws";
    this.onStatus({ driver: "local-daemon", state: "connecting", detail: `Connecting ${wsUrl}...` });

    return new Promise((resolve) => {
      const ws = new WebSocket(wsUrl);
      ws.binaryType = "arraybuffer";
      this.ws = ws;

      ws.addEventListener("open", () => {
        this.running = true;
        this.onStatus({
          driver: "local-daemon",
          state: "running",
          detail: `Connected to local cardputer-emud (${this.baseUrl})`,
        });
        resolve();
      });

      ws.addEventListener("message", (ev) => {
        if (ev.data instanceof ArrayBuffer) {
          const buf = ev.data;
          if (buf.byteLength === 1 + 8 + 240 * 135 * 2) {
            const u8 = new Uint8Array(buf);
            if (u8[0] === 0x01) {
              const dv = new DataView(buf);
              const seqLo = dv.getUint32(1, true);
              // Copy frame payload out of unaligned offset 9 into aligned Uint16Array(32400)
              const fbBytes = u8.slice(9);
              const rgb565 = new Uint16Array(fbBytes.buffer, fbBytes.byteOffset, 240 * 135);
              this.onFrame(rgb565, seqLo);
            }
          }
          return;
        }
        if (typeof ev.data === "string") {
          try {
            const msg = JSON.parse(ev.data);
            if (msg.type === "telemetry") {
              this.onTelemetry(msg);
            } else if (msg.type === "serial_tx" && msg.data) {
              this.onSerial(msg.data);
            }
          } catch {
            // Ignore malformed text frame
          }
        }
      });

      ws.addEventListener("close", () => {
        this.running = false;
        this.onStatus({ driver: "local-daemon", state: "closed", detail: "WebSocket disconnected" });
        resolve();
      });

      ws.addEventListener("error", () => {
        this.onStatus({ driver: "local-daemon", state: "error", detail: "Local daemon unreachable" });
        resolve();
      });
    });
  }

  async stop() {
    this.running = false;
    if (this.ws) {
      try {
        this.ws.close();
      } catch {
        // Ignore
      }
      this.ws = null;
    }
  }

  _sendJson(obj) {
    if (this.ws && this.ws.readyState === WebSocket.OPEN) {
      this.ws.send(JSON.stringify(obj));
    }
  }

  async reset() {
    this._sendJson({ type: "reset" });
  }

  pushKey(rawCode, pressed) {
    this._sendJson({ type: "key", raw: rawCode, pressed: Boolean(pressed) });
  }

  setG0(pressed) {
    this._sendJson({ type: "g0", pressed: Boolean(pressed) });
  }

  sendSerial(text) {
    this._sendJson({ type: "serial_rx", data: String(text) });
  }

  inject(kind, payload) {
    this._sendJson({ type: "inject", kind, payload });
  }

  async loadFirmwareBin(flash8MbUint8, name = "custom.bin", rawOriginalUint8 = null) {
    const payload = rawOriginalUint8 || flash8MbUint8;
    this.onStatus({ driver: "local-qemu", state: "loading", detail: `Booting ${name} in local QEMU...` });
    const res = await fetch(`${this.baseUrl}/api/load-firmware?name=${encodeURIComponent(name)}`, {
      method: "POST",
      headers: { "Content-Type": "application/octet-stream" },
      body: payload,
    });
    const data = await res.json();
    if (!res.ok || !data.ok) {
      throw new Error(data.error || `HTTP ${res.status}`);
    }
    this.onStatus({
      driver: "local-qemu",
      state: "running",
      detail: `Running ${name} on local QEMU esp32s3`,
    });
    return data;
  }

  async loadSdImage(sdUint8, name = "sd.img") {
    const res = await fetch(`${this.baseUrl}/api/load-sd?name=${encodeURIComponent(name)}`, {
      method: "POST",
      headers: { "Content-Type": "application/octet-stream" },
      body: sdUint8,
    });
    const data = await res.json();
    if (!res.ok || !data.ok) {
      throw new Error(data.error || `HTTP ${res.status}`);
    }
    return data;
  }

  async writeSdFile(path, uint8) {
    await fetch(`${this.baseUrl}/api/sd-file?path=${encodeURIComponent(path)}`, {
      method: "POST",
      headers: { "Content-Type": "application/octet-stream" },
      body: uint8,
    });
  }
}
