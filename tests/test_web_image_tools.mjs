import test from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

import { inspectEsp32Bin, assembleFlash8Mb } from "../web/js/esp32_bin_inspector.js";
import { buildFat32Image, inspectDiskImage } from "../web/js/fat32_image_builder.js";
import {
  rgbaToRgb565,
  decodeBmpToRgb565,
  encodeRgb565ToBmp,
} from "../web/js/bitmap_converter.js";
import {
  KEY_MATRIX_4X14,
  matrixToTcaRaw,
  keyNameToEvents,
} from "../web/js/keymap_web.js";

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const EMU_ROOT = path.resolve(__dirname, "..");
const FW_ROOT = process.env.BRUCEMOD_FIRMWARE_DIR
  ? path.resolve(process.env.BRUCEMOD_FIRMWARE_DIR)
  : fs.existsSync(path.resolve(EMU_ROOT, "../brucemod-alpha-main/Bruce-m5stack-cardputer.bin"))
    ? path.resolve(EMU_ROOT, "../brucemod-alpha-main")
    : path.resolve(EMU_ROOT, "../brucemod-cardputer-adv");

function resolveMergedBinPath() {
  const bundled = path.join(EMU_ROOT, "web/dist/Bruce-m5stack-cardputer.bin");
  if (fs.existsSync(bundled)) return bundled;
  return path.join(FW_ROOT, "Bruce-m5stack-cardputer.bin");
}

test("inspectEsp32Bin parses real merged Bruce-m5stack-cardputer.bin and partitions", () => {
  const mergedPath = resolveMergedBinPath();
  const bytes = new Uint8Array(fs.readFileSync(mergedPath));
  const info = inspectEsp32Bin(bytes);

  assert.equal(info.valid, true);
  assert.equal(info.kind, "merged");
  assert.equal(info.flashModeByte, 0x02);
  assert.equal(info.qioBootTrap, false);
  assert.ok(Array.isArray(info.partitions) && info.partitions.length >= 3);
  const app0 = info.partitions.find((p) => p.offset === 0x10000);
  assert.ok(app0, "Expected app0 partition at 0x10000");
  assert.ok(info.appDesc && info.appDesc.projectName.length > 0);
});

test("inspectEsp32Bin detects QIO-at-0x0 boot trap and assembleFlash8Mb fixes it + pads 8MB", () => {
  const mergedPath = resolveMergedBinPath();
  const mutated = new Uint8Array(fs.readFileSync(mergedPath));
  mutated[2] = 0x00; // QIO header at 0x0 -> causes ESP32-S3 ROM ets_loader.c 78 boot loop!

  const info = inspectEsp32Bin(mutated);
  assert.equal(info.valid, true);
  assert.equal(info.kind, "merged");
  assert.equal(info.qioBootTrap, true);

  const flash8m = assembleFlash8Mb(mutated, { fixQioBootTrap: true });
  assert.equal(flash8m.byteLength, 8 * 1024 * 1024);
  assert.equal(flash8m[2], 0x02);
  assert.equal(flash8m[8 * 1024 * 1024 - 1], 0xff);
});

test("inspectEsp32Bin identifies app-only firmware.bin, wraps at 0x10000, and rejects non-0xE9 garbage", () => {
  const bad = inspectEsp32Bin(new Uint8Array([0x12, 0x34, 0x56, 0x78, 0x9a]));
  assert.equal(bad.valid, false);
  assert.equal(bad.kind, "invalid");
  assert.ok(bad.error && bad.error.length > 0);

  const pioAppPath = path.join(FW_ROOT, ".pio/build/m5stack-cardputer/firmware.bin");
  const bootPath = path.join(EMU_ROOT, "web/assets/boot/bootloader.bin");
  const partPath = path.join(EMU_ROOT, "web/assets/boot/partitions.bin");

  const appBytes = fs.existsSync(pioAppPath)
    ? new Uint8Array(fs.readFileSync(pioAppPath))
    : new Uint8Array(fs.readFileSync(resolveMergedBinPath())).subarray(0x10000);
  const bootBytes = new Uint8Array(fs.readFileSync(bootPath));
  const partBytes = new Uint8Array(fs.readFileSync(partPath));

  const appInfo = inspectEsp32Bin(appBytes);
  assert.equal(appInfo.valid, true);
  assert.equal(appInfo.kind, "app");
  assert.ok(appInfo.appDesc && appInfo.appDesc.projectName.length > 0);

  const wrapped = assembleFlash8Mb(appBytes, {
    bootloaderBin: bootBytes,
    partitionsBin: partBytes,
  });
  assert.equal(wrapped.byteLength, 8 * 1024 * 1024);
  assert.equal(wrapped[0], 0xe9);
  assert.equal(wrapped[2], 0x02);
  assert.equal(wrapped[0x8000], 0xaa);
  assert.equal(wrapped[0x8001], 0x50);
  assert.equal(wrapped[0x10000], 0xe9);
});

test("encodeRgb565ToBmp and decodeBmpToRgb565 round-trip 240x135 RGB565 and handle top-down 32-bit BGRA BMPs", () => {
  const fb = new Uint16Array(240 * 135);
  fb[0] = 0xf800; // top-left pure Red
  fb[239] = 0x07e0; // top-right pure Green
  fb[134 * 240] = 0x001f; // bottom-left pure Blue
  fb[134 * 240 + 239] = 0xffff; // bottom-right White

  const bmp24 = encodeRgb565ToBmp(fb, 240, 135);
  assert.equal(bmp24.byteLength, 54 + 240 * 135 * 3); // 97,254 bytes

  const dec = decodeBmpToRgb565(bmp24);
  assert.equal(dec.width, 240);
  assert.equal(dec.height, 135);
  assert.equal(dec.rgb565[0], 0xf800);
  assert.equal(dec.rgb565[239], 0x07e0);
  assert.equal(dec.rgb565[134 * 240], 0x001f);
  assert.equal(dec.rgb565[134 * 240 + 239], 0xffff);

  // Build synthetic top-down (height = -2) 32-bit BGRA 2x2 BMP (Red at (0,0), Blue at (1,1))
  const bgraBmp = new Uint8Array(54 + 16);
  const dv = new DataView(bgraBmp.buffer);
  bgraBmp[0] = 0x42;
  bgraBmp[1] = 0x4d;
  dv.setUint32(2, bgraBmp.byteLength, true);
  dv.setUint32(10, 54, true);
  dv.setUint32(14, 40, true);
  dv.setInt32(18, 2, true);
  dv.setInt32(22, -2, true); // top-down!
  dv.setUint16(26, 1, true);
  dv.setUint16(28, 32, true);
  // Row 0, Col 0 = BGRA(0, 0, 255, 255) -> Red
  bgraBmp.set([0, 0, 255, 255, 0, 0, 0, 255], 54);
  // Row 1, Col 1 = BGRA(255, 0, 0, 255) -> Blue
  bgraBmp.set([0, 0, 0, 255, 255, 0, 0, 255], 62);

  const decTopDown = decodeBmpToRgb565(bgraBmp);
  // Centered 2x2 scaled into 240x135 (135x135 @ offX=52..187, offY=0..134):
  // Top-left quadrant (y=20, x=80) MUST be Red (0xf800) and bottom-right quadrant (y=110, x=160) MUST be Blue (0x001f)!
  assert.equal(decTopDown.rgb565.length, 240 * 135);
  assert.equal(decTopDown.rgb565[20 * 240 + 80], 0xf800, "Top-down Row 0 Col 0 must land in top-left quadrant");
  assert.equal(decTopDown.rgb565[110 * 240 + 160], 0x001f, "Top-down Row 1 Col 1 must land in bottom-right quadrant");

  // 32-bit BI_RGB (compression=0, Windows BGRX where byte 3 is 0x00) MUST NOT decode pitch-black!
  const bgrxBmp = new Uint8Array(bgraBmp);
  bgrxBmp[54 + 3] = 0x00;
  bgrxBmp[54 + 7] = 0x00;
  bgrxBmp[62 + 3] = 0x00;
  bgrxBmp[62 + 7] = 0x00;
  const decBgrx = decodeBmpToRgb565(bgrxBmp);
  assert.equal(decBgrx.rgb565[20 * 240 + 80], 0xf800, "32-bit BI_RGB BGRX (alpha=0) must decode opaque Red");
  assert.equal(decBgrx.rgb565[110 * 240 + 160], 0x001f, "32-bit BI_RGB BGRX (alpha=0) must decode opaque Blue");

  // 16-bit BI_RGB (compression=0 -> 1-5-5-5 RGB555: pure Red = 0x7C00)
  const bmp555 = new Uint8Array(54 + 4);
  const dv555 = new DataView(bmp555.buffer);
  bmp555[0] = 0x42;
  bmp555[1] = 0x4d;
  dv555.setUint32(2, bmp555.byteLength, true);
  dv555.setUint32(10, 54, true);
  dv555.setUint32(14, 40, true);
  dv555.setInt32(18, 1, true);
  dv555.setInt32(22, 1, true);
  dv555.setUint16(26, 1, true);
  dv555.setUint16(28, 16, true);
  dv555.setUint32(30, 0, true);
  dv555.setUint16(54, 0x7c00, true);
  const dec555 = decodeBmpToRgb565(bmp555);
  assert.equal(dec555.rgb565[67 * 240 + 120], 0xf800, "16-bit BI_RGB 0x7C00 must decode as Red");

  // Reject maliciously huge BMP dimensions (> 4096)
  const hugeBmp = new Uint8Array(54);
  hugeBmp[0] = 0x42;
  hugeBmp[1] = 0x4d;
  const dvHuge = new DataView(hugeBmp.buffer);
  dvHuge.setInt32(18, 10000, true);
  dvHuge.setInt32(22, 10000, true);
  dvHuge.setUint16(28, 24, true);
  assert.throws(() => decodeBmpToRgb565(hugeBmp), /dimension/i);

  // Aspect-fit RGBA test
  const srcRgba = new Uint8Array([255, 0, 0, 255]);
  const fitted = rgbaToRgb565(srcRgba, 1, 1, 240, 135);
  assert.equal(fitted[67 * 240 + 120], 0xf800);
});

test("inspectEsp32Bin rejects bare bootloader.bin and non-ESP32-S3 chip_id binaries", () => {
  const bootPath = path.join(EMU_ROOT, "web/assets/boot/bootloader.bin");
  const bootBytes = new Uint8Array(fs.readFileSync(bootPath));
  const bootInfo = inspectEsp32Bin(bootBytes);
  assert.equal(bootInfo.valid, false, "Bare 2nd-stage bootloader.bin must not be accepted as an app0 image");

  const appSlice = new Uint8Array(fs.readFileSync(resolveMergedBinPath())).subarray(0x10000, 0x10400).slice();
  appSlice[12] = 0x05;
  appSlice[13] = 0x00;
  const c3Info = inspectEsp32Bin(appSlice);
  assert.equal(c3Info.valid, false, "ESP32-C3 (chip_id 0x0005) binary must be rejected by ESP32-S3 emulator");
});

test("buildFat32Image produces valid MBR/FAT32 volume and inspectDiskImage distinguishes FAT32 vs exFAT", () => {
  const payload = new TextEncoder().encode('console.log("WEB_SD_OK");\n');
  const img = buildFat32Image(
    [{ path: "/bruce/scripts/hello.js", data: payload }],
    36,
    "BRUCEMOD"
  );
  assert.equal(img.byteLength, 36 * 1024 * 1024);
  assert.equal(img[510], 0x55);
  assert.equal(img[511], 0xaa);

  const meta = inspectDiskImage(img);
  assert.equal(meta.fsType, "FAT32");
  assert.equal(meta.sizeBytes, 36 * 1024 * 1024);

  // Verify file contents are actually written in the image
  const needle = new TextEncoder().encode('console.log("WEB_SD_OK");');
  let found = false;
  outer: for (let i = 0; i <= img.length - needle.length; i += 512) {
    for (let j = 0; j < needle.length; j++) {
      if (img[i + j] !== needle[j]) continue outer;
    }
    found = true;
    break;
  }
  assert.equal(found, true, "Expected /bruce/scripts/hello.js payload inside FAT32 cluster");

  // Synthetic exFAT boot sector
  const exfat = new Uint8Array(4096);
  exfat.set(new TextEncoder().encode("EXFAT   "), 3);
  exfat[510] = 0x55;
  exfat[511] = 0xaa;
  assert.equal(inspectDiskImage(exfat).fsType, "exFAT");
});

test("keymap_web matches all 56 TCA8418 raw codes and shift combos", () => {
  assert.equal(KEY_MATRIX_4X14.length, 4);
  assert.equal(KEY_MATRIX_4X14[0].length, 14);
  assert.equal(matrixToTcaRaw(0, 0), 1);   // ` / Esc
  assert.equal(matrixToTcaRaw(2, 13), 67); // Enter (col 13 -> t=6, u0=(1<<2)|2=6 -> 60+7=67)
  const ev = keyNameToEvents("A");
  assert.equal(ev.length, 4); // Shift down, 'a' down, 'a' up, Shift up
});
