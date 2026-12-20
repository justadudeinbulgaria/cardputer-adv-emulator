/**
 * Dedicated ES Module Web Worker driving `qemu-system-xtensa.wasm` (`-M esp32s3`).
 * Boots real compiled ESP32-S3 Xtensa `.bin` flash images + FAT32 `.img` SD volumes
 * completely client-side in the user's browser!
 */

let mod = null;
let pollTimer = null;

async function startQemuWithFlash(flash8MbBytes, sdImgBytes, imageName) {
  if (pollTimer) {
    clearInterval(pollTimer);
    pollTimer = null;
  }

  self.postMessage({
    type: "status",
    driver: "qemu-xtensa.wasm",
    state: "loading",
    detail: `Loading QEMU ESP32-S3 WASM & ROM for ${imageName}...`,
  });

  const [{ default: createQemuXtensa }, romRes] = await Promise.all([
    import("../../dist/qemu-system-xtensa.js"),
    fetch("../../dist/esp32s3-rom/esp32s3_rev0_rom.bin"),
  ]);
  if (!romRes.ok) {
    throw new Error(`Failed loading esp32s3_rev0_rom.bin (HTTP ${romRes.status})`);
  }
  const romBytes = new Uint8Array(await romRes.arrayBuffer());

  mod = await createQemuXtensa({
    noInitialRun: true,
    locateFile: (file) => new URL(`../../dist/${file}`, import.meta.url).href,
    print: (txt) => self.postMessage({ type: "serial_tx", data: txt + "\n" }),
    printErr: (txt) => self.postMessage({ type: "serial_tx", data: txt + "\n" }),
  });

  try {
    mod.FS.mkdir("/rom");
  } catch {
    // Exists
  }
  mod.FS.writeFile("/rom/esp32s3_rev0_rom.bin", romBytes);
  mod.FS.writeFile("/flash.bin", new Uint8Array(flash8MbBytes));

  const args = [
    "-M",
    "esp32s3",
    "-m",
    "0",
    "-accel",
    "tcg,tb-size=32",
    "-L",
    "/rom",
    "-drive",
    "file=/flash.bin,if=mtd,format=raw",
    "-nographic",
    "-monitor",
    "none",
    "-no-reboot",
    "-serial",
    "stdio",
  ];
  if (sdImgBytes && sdImgBytes.byteLength >= 512) {
    const rawSd = new Uint8Array(sdImgBytes);
    // QEMU's sd_realize requires SD card images to have a power-of-2 byte size (>= 1 MiB)
    let pow2 = 1024 * 1024;
    while (pow2 < rawSd.byteLength) pow2 *= 2;
    let sdForQemu = rawSd;
    if (pow2 !== rawSd.byteLength) {
      sdForQemu = new Uint8Array(pow2);
      sdForQemu.set(rawSd);
    }
    mod.FS.writeFile("/sd.img", sdForQemu);
    args.push("-drive", "file=/sd.img,if=sd,format=raw");
  }

  self.postMessage({
    type: "status",
    driver: "qemu-xtensa.wasm",
    state: "running",
    detail: `Executing ${imageName} on client-side QEMU ESP32-S3 (TCG Interpreter)`,
  });

  // With -sPROXY_TO_PTHREAD=1, callMain spawns QEMU main loop on a pthread Worker and returns immediately!
  mod.callMain(args);

  let lastSeq = 0;
  let tickCount = 0;
  const serDrainPtr = mod._malloc(2048);

  pollTimer = setInterval(() => {
    if (!mod) return;
    const seq = mod._cardputer_qemu_frame_seq() >>> 0;
    const fbPtr = mod._cardputer_qemu_fb_ptr() >>> 0;
    if (seq !== lastSeq && fbPtr > 0) {
      lastSeq = seq;
      const u16Off = fbPtr >>> 1;
      const copy = new Uint16Array(240 * 135);
      copy.set(mod.HEAPU16.subarray(u16Off, u16Off + 240 * 135));
      self.postMessage({ type: "frame", seq, buffer: copy.buffer }, [copy.buffer]);
    }

    const nSer = mod._cardputer_qemu_serial_tx_drain(serDrainPtr, 2048);
    if (nSer > 0) {
      const bytes = mod.HEAPU8.slice(serDrainPtr, serDrainPtr + nSer);
      const txt = new TextDecoder("utf-8", { fatal: false }).decode(bytes);
      self.postMessage({ type: "serial_tx", data: txt });
    }

    tickCount++;
    if (tickCount % 8 === 0) {
      const flags = mod._cardputer_qemu_flags() >>> 0;
      const bat = mod._cardputer_qemu_battery_mv() >>> 0;
      self.postMessage({
        type: "telemetry",
        tele: {
          driver: "qemu-xtensa.wasm (ESP32-S3 Xtensa)",
          battery_mv: bat,
          sd_mounted: Boolean(flags & 1),
          speaker_on: Boolean(flags & 2),
          mic_on: Boolean(flags & 4),
        },
      });
    }
  }, 40);
}

self.onmessage = async (e) => {
  const msg = e.data || {};
  try {
    if (msg.type === "boot") {
      await startQemuWithFlash(msg.flashBuffer, msg.sdBuffer, msg.name || "firmware.bin");
      return;
    }
    if (!mod) return;
    if (msg.type === "key") {
      mod._cardputer_qemu_push_key(msg.raw & 0x7f, msg.pressed ? 1 : 0);
    } else if (msg.type === "g0") {
      mod._cardputer_qemu_set_g0(msg.pressed ? 1 : 0);
    } else if (msg.type === "battery") {
      mod._cardputer_qemu_set_battery_mv(Number(msg.mv) | 0);
    } else if (msg.type === "serial_rx" && msg.data) {
      const bytes = new TextEncoder().encode(String(msg.data));
      const ptr = mod._malloc(bytes.length);
      mod.HEAPU8.set(bytes, ptr);
      mod._cardputer_qemu_serial_rx(ptr, bytes.length);
      mod._free(ptr);
    }
  } catch (err) {
    self.postMessage({
      type: "status",
      driver: "qemu-xtensa.wasm",
      state: "error",
      detail: `QEMU WASM error: ${err?.message || err}`,
    });
  }
};
