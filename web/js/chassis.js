/**
 * Interactive M5Stack Cardputer ADV Chassis Renderer:
 * - Fast 240x135 RGB565 -> RGBA32 lookup-table Canvas renderer
 * - 4x14 Tactile Key Matrix (mouse, touch, sticky Fn/Shift/Ctrl/Opt/Alt chords + PC keyboard)
 * - G0 Side Button (supports 4-second FORCE CLOSE hold)
 * - RGB LED & WebAudio ES8311 tone synthesizer
 * - 1-click PNG & 24-bit BMP screen download
 */

import {
  CARDPUTER_WIDTH,
  CARDPUTER_HEIGHT,
  encodeRgb565ToBmp,
} from "./bitmap_converter.js";
import {
  KEY_MATRIX_4X14,
  matrixToTcaRaw,
  domKeyEventToCardputerCoords,
} from "./keymap_web.js";

// Precompute 65,536-entry RGB565 -> little-endian ABGR32 table for sub-0.2ms 240x135 blits
const RGB565_TO_ABGR32 = new Uint32Array(65536);
for (let v = 0; v < 65536; v++) {
  const r5 = (v >>> 11) & 0x1f;
  const g6 = (v >>> 5) & 0x3f;
  const b5 = v & 0x1f;
  const r = (r5 << 3) | (r5 >>> 2);
  const g = (g6 << 2) | (g6 >>> 4);
  const b = (b5 << 3) | (b5 >>> 2);
  RGB565_TO_ABGR32[v] = (0xff << 24) | (b << 16) | (g << 8) | r;
}

const STICKY_MOD_COORDS = new Set(["2,0", "2,1", "3,0", "3,1", "3,2"]);

export class CardputerChassis {
  constructor({
    canvas,
    kbdContainer,
    g0Button,
    ledEl,
    onKeyEvent,
    onG0Event,
    onShortcutScreenshot,
  }) {
    this.canvas = canvas;
    this.ctx = canvas.getContext("2d", { alpha: false });
    this.imageData = this.ctx.createImageData(CARDPUTER_WIDTH, CARDPUTER_HEIGHT);
    this.rgba32View = new Uint32Array(this.imageData.data.buffer);
    this.lastRgb565 = new Uint16Array(CARDPUTER_WIDTH * CARDPUTER_HEIGHT);

    this.kbdContainer = kbdContainer;
    this.g0Button = g0Button;
    this.ledEl = ledEl;
    this.onKeyEvent = onKeyEvent || (() => {});
    this.onG0Event = onG0Event || (() => {});
    this.onShortcutScreenshot = onShortcutScreenshot || (() => {});

    this.keyEls = new Map();
    this.latchedMods = new Set();
    this.activePcKeys = new Map();
    this.audioEnabled = false;
    this.audioCtx = null;

    this._buildKeyboard();
    this._bindG0();
    this._bindPcKeyboard();
    this.renderBootSplash("READY — SELECT MODE OR DROP IMAGE");
  }

  renderRgb565(rgb565) {
    if (!rgb565 || rgb565.length < CARDPUTER_WIDTH * CARDPUTER_HEIGHT) return;
    this.lastRgb565.set(rgb565.subarray(0, CARDPUTER_WIDTH * CARDPUTER_HEIGHT));
    const dst = this.rgba32View;
    for (let i = 0; i < CARDPUTER_WIDTH * CARDPUTER_HEIGHT; i++) {
      dst[i] = RGB565_TO_ABGR32[rgb565[i] & 0xffff];
    }
    this.ctx.putImageData(this.imageData, 0, 0);
  }

  renderBootSplash(caption = "") {
    this.ctx.fillStyle = "#050814";
    this.ctx.fillRect(0, 0, CARDPUTER_WIDTH, CARDPUTER_HEIGHT);
    this.ctx.strokeStyle = "#f97316";
    this.ctx.lineWidth = 2;
    this.ctx.strokeRect(3, 3, CARDPUTER_WIDTH - 6, CARDPUTER_HEIGHT - 6);
    this.ctx.fillStyle = "#fb923c";
    this.ctx.font = "bold 13px monospace";
    this.ctx.fillText("BruceMod Cardputer ADV", 24, 52);
    this.ctx.fillStyle = "#38bdf8";
    this.ctx.font = "10px monospace";
    this.ctx.fillText(caption.slice(0, 34), 16, 78);
  }

  setLedColor(rgb24) {
    if (!this.ledEl) return;
    if (!rgb24) {
      this.ledEl.style.background = "#22c55e";
      this.ledEl.style.boxShadow = "0 0 8px rgba(34,197,94,0.6)";
      return;
    }
    const hex = `#${(rgb24 & 0xffffff).toString(16).padStart(6, "0")}`;
    this.ledEl.style.background = hex;
    this.ledEl.style.boxShadow = `0 0 12px ${hex}`;
  }

  beep(freqHz = 880, durationMs = 40) {
    if (!this.audioEnabled) return;
    try {
      if (!this.audioCtx) {
        const AC = window.AudioContext || window.webkitAudioContext;
        if (!AC) return;
        this.audioCtx = new AC();
      }
      const osc = this.audioCtx.createOscillator();
      const gain = this.audioCtx.createGain();
      osc.frequency.value = freqHz;
      gain.gain.value = 0.04;
      osc.connect(gain);
      gain.connect(this.audioCtx.destination);
      osc.start();
      osc.stop(this.audioCtx.currentTime + durationMs / 1000);
    } catch {
      // Ignore autoplay blocks
    }
  }

  downloadPng(filename = "cardputer_screen.png") {
    const url = this.canvas.toDataURL("image/png");
    const a = document.createElement("a");
    a.href = url;
    a.download = filename;
    a.click();
  }

  downloadBmp(filename = "cardputer_screen.bmp") {
    const bmpBytes = encodeRgb565ToBmp(this.lastRgb565, CARDPUTER_WIDTH, CARDPUTER_HEIGHT);
    const blob = new Blob([bmpBytes], { type: "image/bmp" });
    const url = URL.createObjectURL(blob);
    const a = document.createElement("a");
    a.href = url;
    a.download = filename;
    a.click();
    setTimeout(() => URL.revokeObjectURL(url), 1500);
  }

  _buildKeyboard() {
    this.kbdContainer.innerHTML = "";
    KEY_MATRIX_4X14.forEach((row, r) => {
      row.forEach(([v1, v2, badge], c) => {
        const key = `${r},${c}`;
        const raw = matrixToTcaRaw(r, c);
        const btn = document.createElement("button");
        btn.type = "button";
        btn.className = "keycap";
        btn.dataset.coord = key;
        btn.dataset.raw = String(raw);
        if (r === 2 && c === 0) btn.classList.add("mod-fn");
        if ((r === 2 && c === 1) || (r === 3 && c === 1)) btn.classList.add("mod-shift");
        if (r === 2 && c === 13) btn.classList.add("mod-enter");

        const priLabel = badge || (v1.length === 1 ? v1.toUpperCase() : v1);
        const secLabel = badge && v1.length === 1 ? v1 : v2 !== v1 && v2.length === 1 ? v2 : "";

        btn.innerHTML = `<span class="key-sec">${secLabel}</span><span class="key-pri">${priLabel}</span>`;

        btn.addEventListener("pointerdown", (ev) => {
          ev.preventDefault();
          if (STICKY_MOD_COORDS.has(key)) {
            if (this.latchedMods.has(key)) {
              this.latchedMods.delete(key);
              btn.classList.remove("latched");
              this.onKeyEvent(raw, false);
            } else {
              this.latchedMods.add(key);
              btn.classList.add("latched");
              this.onKeyEvent(raw, true);
            }
            return;
          }
          btn.classList.add("pressed");
          this.onKeyEvent(raw, true);
        });

        const release = () => {
          if (STICKY_MOD_COORDS.has(key)) return;
          if (!btn.classList.contains("pressed")) return;
          btn.classList.remove("pressed");
          this.onKeyEvent(raw, false);
          this._releaseLatchedMods();
        };
        btn.addEventListener("pointerup", release);
        btn.addEventListener("pointerleave", release);
        btn.addEventListener("pointercancel", release);

        this.keyEls.set(key, btn);
        this.kbdContainer.appendChild(btn);
      });
    });
  }

  _releaseLatchedMods() {
    if (this.latchedMods.size === 0) return;
    for (const key of Array.from(this.latchedMods)) {
      const [r, c] = key.split(",").map(Number);
      const raw = matrixToTcaRaw(r, c);
      const el = this.keyEls.get(key);
      if (el) el.classList.remove("latched");
      this.onKeyEvent(raw, false);
    }
    this.latchedMods.clear();
  }

  _bindG0() {
    if (!this.g0Button) return;
    let held = false;
    this.g0Button.addEventListener("pointerdown", (e) => {
      e.preventDefault();
      held = true;
      this.g0Button.classList.add("held");
      this.onG0Event(true);
    });
    const up = () => {
      if (!held) return;
      held = false;
      this.g0Button.classList.remove("held");
      this.onG0Event(false);
    };
    this.g0Button.addEventListener("pointerup", up);
    this.g0Button.addEventListener("pointerleave", up);
    this.g0Button.addEventListener("pointercancel", up);
  }

  _bindPcKeyboard() {
    const isTypingInForm = (target) => {
      if (!target) return false;
      const tag = target.tagName;
      return tag === "INPUT" || tag === "TEXTAREA" || tag === "SELECT" || target.isContentEditable;
    };

    window.addEventListener("keydown", (e) => {
      if (isTypingInForm(e.target)) return;
      if (e.repeat) {
        e.preventDefault();
        return;
      }
      const coords = domKeyEventToCardputerCoords(e);
      if (!coords) return;
      e.preventDefault();

      const needAutoShift =
        e.key.length === 1 &&
        e.shiftKey &&
        !this.activePcKeys.has("ShiftLeft") &&
        !this.activePcKeys.has("ShiftRight");
      const shiftRaw = matrixToTcaRaw(2, 1);
      if (needAutoShift) this.onKeyEvent(shiftRaw, true);

      const raw = matrixToTcaRaw(coords[0], coords[1]);
      const keyId = `${coords[0]},${coords[1]}`;
      this.activePcKeys.set(e.code, { raw, keyId, needAutoShift });
      const el = this.keyEls.get(keyId);
      if (el) el.classList.add("pressed");
      this.onKeyEvent(raw, true);
    });

    window.addEventListener("keyup", (e) => {
      const entry = this.activePcKeys.get(e.code);
      if (!entry) return;
      e.preventDefault();
      this.activePcKeys.delete(e.code);
      const el = this.keyEls.get(entry.keyId);
      if (el) el.classList.remove("pressed");
      this.onKeyEvent(entry.raw, false);
      if (entry.needAutoShift) {
        this.onKeyEvent(matrixToTcaRaw(2, 1), false);
      }
      this._releaseLatchedMods();
    });
  }
}
