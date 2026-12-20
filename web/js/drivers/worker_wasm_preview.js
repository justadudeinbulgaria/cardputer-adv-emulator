/**
 * Dedicated ES Module Web Worker running `brucemod.wasm` at 60 FPS without SharedArrayBuffer.
 */

import createBruceModPreview from "../../dist/brucemod.js";

const pendingKeys = [];
const pendingSerial = [];
const pendingSdFiles = [];
const pendingInjects = [];
let pendingG0 = null;
let pendingBatteryMv = null;

function ensureDirTree(FS, fullPath) {
  const parts = fullPath.split("/").filter(Boolean);
  let cur = "";
  for (let i = 0; i < parts.length - 1; i++) {
    cur += "/" + parts[i];
    try {
      FS.mkdir(cur);
    } catch {
      // Already exists
    }
  }
}

self.onmessage = (e) => {
  const msg = e.data || {};
  switch (msg.type) {
    case "key":
      pendingKeys.push([msg.raw & 0x7f, msg.pressed ? 1 : 0]);
      break;
    case "g0":
      pendingG0 = msg.pressed ? 1 : 0;
      break;
    case "serial_rx":
      if (msg.data) pendingSerial.push(String(msg.data));
      break;
    case "sd_file":
      if (msg.path && msg.bytes) {
        pendingSdFiles.push({ path: msg.path, bytes: new Uint8Array(msg.bytes) });
      }
      break;
    case "battery":
      pendingBatteryMv = Number(msg.mv) | 0;
      break;
    case "inject":
      pendingInjects.push({ kind: msg.kind, payload: msg.payload });
      break;
    default:
      break;
  }
};

async function boot() {
  try {
    let lastFrameSeq = 0;
    let lastTeleMs = 0;

    const mod = await createBruceModPreview({
      print: (txt) => self.postMessage({ type: "serial_tx", data: txt + "\n" }),
      printErr: (txt) => console.warn("[brucemod.wasm]", txt),
    });

    mod._onSchedulerTick = (fbByteOff, frameSeq, serPtr, serLen, telePtr) => {
      // 1. Drain queued inputs while WASM is in Normal (non-suspended) execution state
      while (pendingKeys.length > 0) {
        const [raw, pressed] = pendingKeys.shift();
        mod._emu_wasm_push_key(raw, pressed);
      }
      if (pendingG0 !== null) {
        mod._emu_wasm_set_g0(pendingG0);
        pendingG0 = null;
      }
      if (pendingBatteryMv !== null) {
        mod._emu_wasm_set_battery_mv(pendingBatteryMv);
        pendingBatteryMv = null;
      }
      while (pendingSerial.length > 0) {
        const s = pendingSerial.shift();
        const len = mod.lengthBytesUTF8(s);
        const ptr = mod._malloc(len + 1);
        mod.stringToUTF8(s, ptr, len + 1);
        mod._emu_wasm_serial_write(ptr, len);
        mod._free(ptr);
      }
      while (pendingSdFiles.length > 0) {
        const f = pendingSdFiles.shift();
        const fsPath = "/sd/" + f.path.replace(/^\/+/, "");
        ensureDirTree(mod.FS, fsPath);
        mod.FS.writeFile(fsPath, f.bytes);
      }
      while (pendingInjects.length > 0) {
        const inj = pendingInjects.shift();
        const bytes = inj.payload instanceof Uint8Array ? inj.payload : new Uint8Array(inj.payload || []);
        const ptr = mod._malloc(Math.max(1, bytes.length));
        mod.HEAPU8.set(bytes, ptr);
        mod._emu_wasm_inject_radio(inj.kind, ptr, bytes.length);
        mod._free(ptr);
      }

      // 2. Post serial TX output
      if (serLen > 0) {
        self.postMessage({ type: "serial_tx", data: mod.UTF8ToString(serPtr, serLen) });
      }

      // 3. Post updated 240x135 RGB565 frame
      if (frameSeq !== lastFrameSeq && fbByteOff > 0) {
        lastFrameSeq = frameSeq;
        const u16Off = fbByteOff >>> 1;
        const copy = new Uint16Array(240 * 135);
        copy.set(mod.HEAPU16.subarray(u16Off, u16Off + 240 * 135));
        self.postMessage({ type: "frame", seq: frameSeq, buffer: copy.buffer }, [copy.buffer]);
      }

      // 4. Post telemetry every 250 ms
      const now = performance.now();
      if (now - lastTeleMs >= 250) {
        lastTeleMs = now;
        try {
          const tele = JSON.parse(mod.UTF8ToString(telePtr));
          self.postMessage({ type: "telemetry", tele });
        } catch {
          // Ignore
        }
      }
    };

    self.postMessage({
      type: "status",
      driver: "brucemod.wasm",
      state: "running",
      detail: "60 FPS Quick Browser Preview Running (Client-Side WASM)",
    });

    // Launch cooperative scheduler (yields via Asyncify every ~14 ms)
    mod.ccall("emu_wasm_start", "number", ["number", "number"], [1, 1], { async: true });
  } catch (err) {
    self.postMessage({
      type: "status",
      driver: "brucemod.wasm",
      state: "error",
      detail: `WASM boot error: ${err?.message || err}`,
    });
  }
}

boot();
