/**
 * Option A Dual-Mode Hardware Workbench Controller.
 * Enforces the explicit split between:
 *  - Mode "hw":      ESP32-S3 Hardware .bin Emulator (Local QEMU or Browser qemu-xtensa.wasm)
 *  - Mode "preview": Quick Browser Preview (60 FPS brucemod.wasm ease-of-use playground)
 */

import { CardputerChassis } from "./chassis.js";
import { inspectEsp32Bin, assembleFlash8Mb } from "./esp32_bin_inspector.js";
import { buildFat32Image, inspectDiskImage } from "./fat32_image_builder.js";
import {
  CARDPUTER_WIDTH,
  CARDPUTER_HEIGHT,
  rgbaToRgb565,
  decodeBmpToRgb565,
  encodeRgb565ToBmp,
} from "./bitmap_converter.js";
import { LocalWsDriver } from "./drivers/driver_local_ws.js";
import { WasmPreviewDriver } from "./drivers/driver_wasm_preview.js";
import { WasmHwDriver } from "./drivers/driver_wasm_hw.js";

function routeSdPath(filename) {
  const base = filename.replace(/[^a-zA-Z0-9._-]/g, "_");
  const dot = base.lastIndexOf(".");
  const ext = dot >= 0 ? base.slice(dot + 1).toLowerCase() : "";
  if (ext === "js" || ext === "bjs") return `/bruce/scripts/${base}`;
  if (ext === "ir") return `/bruce/ir/${base}`;
  if (ext === "sub" || ext === "rf") return `/bruce/rf/${base}`;
  if (ext === "pcap" || ext === "cap" || ext === "bmp") return `/bruce/captures/${base}`;
  if (ext === "conf") return `/bruce/configs/${base}`;
  if (ext === "json") return `/bruce/tools/${base}`;
  return `/bruce/notes/${base}`;
}

async function decodeBrowserImageToRgb565(file, bytes) {
  const nameLow = file.name.toLowerCase();
  if (nameLow.endsWith(".bmp")) {
    return decodeBmpToRgb565(bytes, CARDPUTER_WIDTH, CARDPUTER_HEIGHT).rgb565;
  }
  const blob = new Blob([bytes], { type: file.type || "image/png" });
  const bmp = await createImageBitmap(blob);
  const off = document.createElement("canvas");
  off.width = bmp.width;
  off.height = bmp.height;
  const octx = off.getContext("2d");
  octx.drawImage(bmp, 0, 0);
  const imgData = octx.getImageData(0, 0, bmp.width, bmp.height);
  bmp.close();
  return rgbaToRgb565(imgData.data, off.width, off.height, CARDPUTER_WIDTH, CARDPUTER_HEIGHT);
}

class WorkbenchApp {
  constructor() {
    this.mode = "preview"; // "hw" | "preview"
    this.localDaemonAvailable = false;
    this.localDaemonUrl = "";
    this.driver = null;
    this.previewOverlayActive = false;
    this.frameCountWindow = 0;
    this.lastFpsTick = performance.now();
    this.totalFrames = 0;
    this.stagedSdFiles = [];
    this.bootAssets = { bootloaderBin: null, partitionsBin: null };

    this.els = {
      connLabel: document.getElementById("driver-connection-label"),
      btnModeHw: document.getElementById("btn-mode-hw"),
      btnModePreview: document.getElementById("btn-mode-preview"),
      banner: document.getElementById("mode-banner"),
      bannerText: document.getElementById("mode-banner-text"),
      fpsPill: document.getElementById("fps-pill"),
      tftWrap: document.getElementById("tft-wrap"),
      canvas: document.getElementById("tft-canvas"),
      frameSeq: document.getElementById("frame-seq-label"),
      led: document.getElementById("rgb-led"),
      g0: document.getElementById("btn-g0"),
      sdPill: document.getElementById("sd-pill"),
      kbd: document.getElementById("kbd-matrix"),
      btnScanlines: document.getElementById("btn-scanlines"),
      btnAudio: document.getElementById("btn-audio"),
      btnShotPng: document.getElementById("btn-shot-png"),
      btnShotBmp: document.getElementById("btn-shot-bmp"),
      btnReset: document.getElementById("btn-reset"),
      dropzone: document.getElementById("image-dropzone"),
      filePicker: document.getElementById("file-picker"),
      guardrail: document.getElementById("guardrail-alert"),
      qioWarn: document.getElementById("qio-trap-warning"),
      qioWarnText: document.getElementById("qio-trap-text"),
      chkFixQio: document.getElementById("chk-fix-qio"),
      btnLoadDefaultBin: document.getElementById("btn-load-default-bin"),
      btnClearOverlay: document.getElementById("btn-clear-preview-overlay"),
      sdFilesList: document.getElementById("sd-files-list"),
      serialLog: document.getElementById("serial-log"),
      serialForm: document.getElementById("serial-form"),
      serialInput: document.getElementById("serial-input"),
      btnSerialClear: document.getElementById("btn-serial-clear"),
      batSlider: document.getElementById("bat-slider"),
      batLabel: document.getElementById("bat-mv-label"),
      metaMode: document.getElementById("meta-mode"),
      metaName: document.getElementById("meta-name"),
      metaKind: document.getElementById("meta-kind"),
      metaApp: document.getElementById("meta-app"),
      metaFlash: document.getElementById("meta-flash"),
      metaParts: document.getElementById("meta-parts"),
      teleDriver: document.getElementById("tele-driver"),
      teleHeap: document.getElementById("tele-heap"),
      teleMinHeap: document.getElementById("tele-min-heap"),
      teleBat: document.getElementById("tele-bat"),
      teleAudio: document.getElementById("tele-audio"),
      teleSd: document.getElementById("tele-sd"),
      teleCoi: document.getElementById("tele-coi"),
    };

    this.chassis = new CardputerChassis({
      canvas: this.els.canvas,
      kbdContainer: this.els.kbd,
      g0Button: this.els.g0,
      ledEl: this.els.led,
      onKeyEvent: (raw, pressed) => this.driver?.pushKey(raw, pressed),
      onG0Event: (pressed) => this.driver?.setG0(pressed),
    });
  }

  async init() {
    this.els.teleCoi.textContent = window.crossOriginIsolated ? "Enabled (SAB Ready)" : "Disabled";
    this._bindUi();
    await this._loadBootAssets();
    await this._probeLocalDaemon();

    const params = new URLSearchParams(window.location.search);
    const requestedMode = params.get("mode");
    if (requestedMode === "hw" || requestedMode === "preview") {
      await this.switchMode(requestedMode);
    } else if (this.localDaemonAvailable) {
      await this.switchMode("hw");
    } else {
      await this.switchMode("preview");
    }

    setInterval(() => this._updateFps(), 1000);
  }

  async _loadBootAssets() {
    try {
      const [bRes, pRes] = await Promise.all([
        fetch("./assets/boot/bootloader.bin"),
        fetch("./assets/boot/partitions.bin"),
      ]);
      if (bRes.ok) this.bootAssets.bootloaderBin = new Uint8Array(await bRes.arrayBuffer());
      if (pRes.ok) this.bootAssets.partitionsBin = new Uint8Array(await pRes.arrayBuffer());
    } catch {
      // Optional offline fallback
    }
  }

  async _probeLocalDaemon() {
    const candidates = [];
    if (window.location.protocol.startsWith("http")) {
      candidates.push(window.location.origin);
    }
    if (!candidates.includes("http://127.0.0.1:8765")) {
      candidates.push("http://127.0.0.1:8765");
    }
    for (const base of candidates) {
      try {
        const ctrl = new AbortController();
        const t = setTimeout(() => ctrl.abort(), 650);
        const res = await fetch(`${base}/api/status`, { signal: ctrl.signal });
        clearTimeout(t);
        if (res.ok) {
          const data = await res.json();
          if (data && data.localDaemon) {
            this.localDaemonAvailable = true;
            this.localDaemonUrl = base;
            return;
          }
        }
      } catch {
        // Static hosting (GitHub Pages / local static server)
      }
    }
  }

  async switchMode(newMode, pendingFirmware = null) {
    this.mode = newMode === "hw" ? "hw" : "preview";
    this.els.guardrail.style.display = "none";
    this.previewOverlayActive = false;
    this.els.btnClearOverlay.style.display = "none";

    if (this.driver) {
      await this.driver.stop();
      this.driver = null;
    }

    const isHw = this.mode === "hw";
    this.els.btnModeHw.classList.toggle("active-hw", isHw);
    this.els.btnModePreview.classList.toggle("active-preview", !isHw);
    this.els.banner.className = `mode-banner ${isHw ? "hw" : "preview"}`;
    this.els.metaMode.textContent = isHw
      ? "ESP32-S3 Hardware .bin Emulator"
      : "Quick Browser Preview (60 FPS WASM)";

    if (isHw) {
      this.els.bannerText.innerHTML =
        "<strong>ESP32-S3 Hardware .bin Mode:</strong> Boots real compiled ESP32-S3 Xtensa flash images (<code>.bin</code>) &amp; FAT32 MicroSD images (<code>.img</code>) on ST7789V2 + TCA8418 + ES8311 hardware models.";
    } else {
      this.els.bannerText.innerHTML =
        "<strong>Quick Browser Preview (Ease-of-Use WASM Port, 60 FPS):</strong> Instant in-browser BruceMod playground with virtual <code>/bruce/</code> SD. Switch to <em>Hardware .bin Mode</em> to execute real ESP32-S3 <code>.bin</code> binaries.";
      this.els.metaName.textContent = "brucemod.wasm (Built-in Preview)";
      this.els.metaKind.textContent = "WebAssembly Preview Port (Not Xtensa .bin)";
      this.els.metaApp.textContent = "BruceMod Cardputer ADV";
      this.els.metaFlash.textContent = "N/A (WASM Linear Memory)";
      this.els.metaParts.textContent = "Virtual /sd + /littlefs (MEMFS)";
      this.els.qioWarn.style.display = "none";
    }

    const callbacks = {
      onFrame: (rgb565, seq) => this._handleFrame(rgb565, seq),
      onSerial: (txt) => this._appendSerial(txt),
      onTelemetry: (tele) => this._handleTelemetry(tele),
      onStatus: (st) => this._handleStatus(st),
    };

    if (isHw) {
      if (this.localDaemonAvailable) {
        this.driver = new LocalWsDriver({ ...callbacks, baseUrl: this.localDaemonUrl });
      } else {
        this.driver = new WasmHwDriver({ ...callbacks, bootAssets: this.bootAssets });
      }
    } else {
      this.driver = new WasmPreviewDriver(callbacks);
    }

    this.chassis.renderBootSplash(isHw ? "STARTING ESP32-S3 HARDWARE MODE..." : "STARTING 60 FPS WASM PREVIEW...");
    await this.driver.start();
    if (!this.driver || !this.driver.running) {
      return;
    }

    if (pendingFirmware && isHw) {
      await this._bootFirmwareInHwMode(pendingFirmware.bytes, pendingFirmware.name);
    }
  }

  _handleFrame(rgb565, seq) {
    this.frameCountWindow++;
    this.totalFrames = seq || this.totalFrames + 1;
    this.els.frameSeq.textContent = `frame #${this.totalFrames}`;
    if (!this.previewOverlayActive) {
      this.chassis.renderRgb565(rgb565);
    }
  }

  _appendSerial(txt) {
    if (!txt) return;
    const log = this.els.serialLog;
    log.textContent += txt;
    if (log.textContent.length > 48000) {
      log.textContent = log.textContent.slice(-36000);
    }
    log.scrollTop = log.scrollHeight;
  }

  _handleTelemetry(tele = {}) {
    if (tele.driver) this.els.teleDriver.textContent = tele.driver;
    if (typeof tele.free_heap === "number") {
      this.els.teleHeap.textContent = `${(tele.free_heap / 1024).toFixed(1)} KB (${tele.free_heap} B)`;
    }
    if (typeof tele.min_free_heap === "number") {
      this.els.teleMinHeap.textContent = `${(tele.min_free_heap / 1024).toFixed(1)} KB`;
    }
    if (typeof tele.battery_mv === "number") {
      this.els.teleBat.textContent = `${tele.battery_mv} mV`;
    }
    if (typeof tele.sd_mounted === "boolean") {
      this.els.sdPill.textContent = tele.sd_mounted ? "SD: Mounted" : "SD: None";
      this.els.teleSd.textContent = tele.sd_mounted ? "Mounted" : "Unmounted";
    }
    if (typeof tele.rgb_led === "number") {
      this.chassis.setLedColor(tele.rgb_led);
    }
    if (tele.speaker_on) {
      this.els.teleAudio.textContent = "Speaker Active";
    } else if (tele.mic_on) {
      this.els.teleAudio.textContent = "Mic Active";
    } else if (tele.driver) {
      this.els.teleAudio.textContent = "Idle";
    }
  }

  _handleStatus(st = {}) {
    const label = st.detail ? `${st.driver}: ${st.detail}` : st.driver || "Ready";
    this.els.connLabel.textContent = label;
    if (st.driver) this.els.teleDriver.textContent = st.driver;
  }

  _updateFps() {
    const now = performance.now();
    const dt = Math.max(0.1, (now - this.lastFpsTick) / 1000);
    const fps = this.frameCountWindow / dt;
    this.frameCountWindow = 0;
    this.lastFpsTick = now;
    this.els.fpsPill.textContent = `${fps.toFixed(1)} FPS`;
  }

  _populateBinMetadata(name, info) {
    this.els.metaName.textContent = name;
    if (!info.valid) {
      this.els.metaKind.textContent = `Invalid (${info.error})`;
      this.els.metaApp.textContent = "--";
      this.els.metaFlash.textContent = "--";
      this.els.metaParts.textContent = "--";
      this.els.qioWarn.style.display = "none";
      return;
    }
    this.els.metaKind.textContent =
      info.kind === "merged"
        ? `Merged 0x0 Flash Image (${(info.sizeBytes / 1048576).toFixed(2)} MB)`
        : `App-Only 0x10000 Image (${(info.sizeBytes / 1048576).toFixed(2)} MB — Auto-Wrapped to 8 MB)`;
    this.els.metaApp.textContent = info.appDesc
      ? `${info.appDesc.projectName} ${info.appDesc.version} (IDF ${info.appDesc.idfVer})`
      : "ESP32-S3 Application";
    this.els.metaFlash.textContent = `Mode=${info.flashModeName} Freq=${info.flashFreqName} Size=${info.flashSizeName}`;
    this.els.metaParts.textContent = info.partitions
      ? info.partitions.map((p) => `${p.name}@0x${p.offset.toString(16)}`).join(", ")
      : "Wrapped with Cardputer 8MB partition table";

    if (info.qioBootTrap) {
      this.els.qioWarn.style.display = "block";
      const targetEl = this.els.qioWarnText || this.els.qioWarn;
      targetEl.textContent =
        "Detected QIO (0x00) at offset 0x0002 — ESP32-S3 1st-stage ROM requires DIO (0x02) and would boot-loop (ets_loader.c 78).";
    } else {
      this.els.qioWarn.style.display = "none";
    }
  }

  async _bootFirmwareInHwMode(bytes, name) {
    const info = inspectEsp32Bin(bytes);
    this._populateBinMetadata(name, info);
    if (!info.valid) {
      this._appendSerial(`[ERROR] Rejected ${name}: ${info.error}\n`);
      return;
    }
    const shouldFixQio = this.els.chkFixQio ? Boolean(this.els.chkFixQio.checked) : true;
    const flash8Mb = assembleFlash8Mb(bytes, {
      bootloaderBin: this.bootAssets.bootloaderBin,
      partitionsBin: this.bootAssets.partitionsBin,
      fixQioBootTrap: shouldFixQio,
    });
    this.previewOverlayActive = false;
    this.els.btnClearOverlay.style.display = "none";
    await this.driver.loadFirmwareBin(flash8Mb, name);
  }

  async handleDroppedFiles(fileList) {
    for (const file of Array.from(fileList)) {
      try {
        const bytes = new Uint8Array(await file.arrayBuffer());
        const low = file.name.toLowerCase();

        // 1. Bitmap / Screen Images (.bmp, .png, .jpg, .jpeg) -> render on 240x135 RGB565 TFT + save to /bruce/captures/
        if (
          low.endsWith(".bmp") ||
          low.endsWith(".png") ||
          low.endsWith(".jpg") ||
          low.endsWith(".jpeg")
        ) {
          const rgb565 = await decodeBrowserImageToRgb565(file, bytes);
          this.previewOverlayActive = true;
          this.els.btnClearOverlay.style.display = "inline-block";
          this.chassis.renderRgb565(rgb565);

          const stem = file.name.replace(/\.[^.]+$/, "");
          const bmpOut = encodeRgb565ToBmp(rgb565, CARDPUTER_WIDTH, CARDPUTER_HEIGHT);
          const sdDest = `/bruce/captures/${stem}.bmp`;
          this.stagedSdFiles.push({ path: sdDest, data: bmpOut });
          await this.driver?.writeSdFile(sdDest, bmpOut);
          this._renderStagedSdList(`Rendered ${file.name} (240x135 RGB565) & staged ${sdDest}`);
          continue;
        }

        // 2. Raw MicroSD Disk Image (.img)
        if (low.endsWith(".img")) {
          const diskInfo = inspectDiskImage(bytes);
          this._renderStagedSdList(
            `Mounted disk image ${file.name} (${(diskInfo.sizeBytes / 1048576).toFixed(1)} MB, FS: ${diskInfo.fsType})`
          );
          await this.driver?.loadSdImage(bytes, file.name);
          continue;
        }

        // 3. ESP32-S3 Firmware Flash Image (.bin)
        if (low.endsWith(".bin")) {
          const info = inspectEsp32Bin(bytes);
          this._populateBinMetadata(file.name, info);
          if (!info.valid) {
            this.els.guardrail.style.display = "block";
            this.els.guardrail.textContent = `Invalid ESP32-S3 .bin (${file.name}): ${info.error}`;
            continue;
          }
          // ANTI-GOAL GUARDRAIL: Never pretend brucemod.wasm executes an uploaded .bin!
          if (this.mode !== "hw") {
            this.els.guardrail.style.display = "block";
            this.els.guardrail.textContent = "";
            const msg = document.createElement("div");
            msg.style.marginBottom = "8px";
            const strong = document.createElement("strong");
            strong.append("Hardware .bin Detected (");
            const codeName = document.createElement("code");
            codeName.textContent = file.name;
            strong.appendChild(codeName);
            strong.append("): ");
            msg.appendChild(strong);
            msg.append(
              "Quick Browser Preview runs the precompiled WASM playground and never fakes executing raw Xtensa .bin binaries."
            );
            const btn = document.createElement("button");
            btn.type = "button";
            btn.className = "btn btn-primary-hw";
            btn.id = "btn-guardrail-switch-hw";
            btn.textContent = `Switch to Hardware .bin Mode & Boot ${file.name}`;
            btn.addEventListener("click", () => {
              this.switchMode("hw", { bytes, name: file.name });
            });
            this.els.guardrail.appendChild(msg);
            this.els.guardrail.appendChild(btn);
            continue;
          }
          await this._bootFirmwareInHwMode(bytes, file.name);
          continue;
        }

        // 4. Loose /bruce/* SD files (.js, .pcap, .ir, .sub, .txt, .conf, .json)
        const dest = routeSdPath(file.name);
        this.stagedSdFiles.push({ path: dest, data: bytes });
        await this.driver?.writeSdFile(dest, bytes);
        this._renderStagedSdList(`Added ${dest} (${bytes.length} B)`);
      } catch (err) {
        const msg = err?.message || String(err);
        this.els.guardrail.style.display = "block";
        this.els.guardrail.textContent = `Failed loading ${file.name}: ${msg}`;
        this._appendSerial(`[ERROR] ${file.name}: ${msg}\n`);
      }
    }
  }

  _renderStagedSdList(latestMsg) {
    const lines = [latestMsg];
    for (const f of this.stagedSdFiles.slice(-8)) {
      lines.push(`• ${f.path} (${f.data.length} B)`);
    }
    this.els.sdFilesList.textContent = "";
    for (const l of lines) {
      const row = document.createElement("div");
      row.textContent = l;
      this.els.sdFilesList.appendChild(row);
    }
  }

  _bindUi() {
    this.els.btnModeHw.addEventListener("click", () => this.switchMode("hw"));
    this.els.btnModePreview.addEventListener("click", () => this.switchMode("preview"));

    this.els.btnScanlines.addEventListener("click", () => {
      this.els.tftWrap.classList.toggle("scanlines");
    });

    this.els.btnAudio.addEventListener("click", () => {
      this.chassis.audioEnabled = !this.chassis.audioEnabled;
      this.els.btnAudio.textContent = `Audio: ${this.chassis.audioEnabled ? "On" : "Off"}`;
      if (this.chassis.audioEnabled) this.chassis.beep(1046, 45);
    });

    this.els.btnShotPng.addEventListener("click", () => this.chassis.downloadPng());
    this.els.btnShotBmp.addEventListener("click", () => this.chassis.downloadBmp());
    this.els.btnReset.addEventListener("click", () => {
      this.previewOverlayActive = false;
      this.els.btnClearOverlay.style.display = "none";
      this.driver?.reset();
    });

    this.els.btnClearOverlay.addEventListener("click", () => {
      this.previewOverlayActive = false;
      this.els.btnClearOverlay.style.display = "none";
    });

    // Tabs
    document.querySelectorAll(".tab-btn").forEach((btn) => {
      btn.addEventListener("click", () => {
        document.querySelectorAll(".tab-btn").forEach((b) => b.classList.remove("active"));
        document.querySelectorAll(".tab-pane").forEach((p) => p.classList.remove("active"));
        btn.classList.add("active");
        document.getElementById(`pane-${btn.dataset.tab}`)?.classList.add("active");
      });
    });

    // Drag & Drop + File Picker
    const dz = this.els.dropzone;
    dz.addEventListener("click", () => this.els.filePicker.click());
    this.els.filePicker.addEventListener("change", (e) => {
      if (e.target.files?.length) this.handleDroppedFiles(e.target.files);
      e.target.value = "";
    });
    dz.addEventListener("dragover", (e) => {
      e.preventDefault();
      dz.classList.add("dragover");
    });
    dz.addEventListener("dragleave", () => dz.classList.remove("dragover"));
    dz.addEventListener("drop", (e) => {
      e.preventDefault();
      dz.classList.remove("dragover");
      if (e.dataTransfer?.files?.length) this.handleDroppedFiles(e.dataTransfer.files);
    });

    this.els.btnLoadDefaultBin.addEventListener("click", async () => {
      try {
        const res = await fetch("./dist/Bruce-m5stack-cardputer.bin");
        if (!res.ok) throw new Error(`HTTP ${res.status}`);
        const bytes = new Uint8Array(await res.arrayBuffer());
        if (this.mode !== "hw") {
          await this.switchMode("hw", { bytes, name: "Bruce-m5stack-cardputer.bin" });
        } else {
          await this._bootFirmwareInHwMode(bytes, "Bruce-m5stack-cardputer.bin");
        }
      } catch (err) {
        if (this.mode !== "hw") await this.switchMode("hw");
        this._appendSerial(`[INFO] Default .bin boot requested (${err.message || "using backend default"})\n`);
      }
    });

    // Serial CLI
    this.els.serialForm.addEventListener("submit", (e) => {
      e.preventDefault();
      const cmd = this.els.serialInput.value;
      if (!cmd.trim()) return;
      this._appendSerial(`> ${cmd}\n`);
      this.driver?.sendSerial(`${cmd}\n`);
      this.els.serialInput.value = "";
    });
    document.querySelectorAll(".serial-quick").forEach((btn) => {
      btn.addEventListener("click", () => {
        const cmd = btn.dataset.cmd;
        this._appendSerial(`> ${cmd}\n`);
        this.driver?.sendSerial(`${cmd}\n`);
      });
    });
    this.els.btnSerialClear.addEventListener("click", () => {
      this.els.serialLog.textContent = "";
    });

    // Radio / GPS / Battery injectors
    this.els.batSlider.addEventListener("input", () => {
      const mv = Number(this.els.batSlider.value);
      this.els.batLabel.textContent = String(mv);
      this.driver?.inject("battery", { mv });
    });
    document.getElementById("btn-inject-wifi")?.addEventListener("click", () => {
      const ssid = document.getElementById("wifi-ssid").value || "TestAP";
      const bssid = document.getElementById("wifi-bssid").value || "3C:0F:02:11:22:33";
      this.driver?.inject("wifi-ap", { ssid, bssid, ch: 6, rssi: -46, auth: 3 });
      this._appendSerial(`[INJECT] WiFi AP ssid=${ssid} bssid=${bssid}\n`);
    });
    document.getElementById("btn-inject-ble")?.addEventListener("click", () => {
      const name = document.getElementById("ble-name").value || "CardputerTag";
      const mac = document.getElementById("ble-mac").value || "AA:BB:CC:11:22:33";
      this.driver?.inject("ble-adv", { name, mac, rssi: -50, burst: 3 });
      this._appendSerial(`[INJECT] BLE Adv name=${name} mac=${mac}\n`);
    });
    document.getElementById("btn-inject-gps")?.addEventListener("click", () => {
      const nmea = document.getElementById("gps-nmea").value;
      this.driver?.inject("gps", { nmea });
      this._appendSerial(`[INJECT] GPS ${nmea}\n`);
    });
  }
}

window.cardputerWorkbench = new WorkbenchApp();
window.addEventListener("DOMContentLoaded", () => {
  window.cardputerWorkbench.init();
});
