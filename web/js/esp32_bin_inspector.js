/**
 * Client-side ESP32-S3 .bin Flash Image Inspector, DIO/QIO Validator & 8 MB Flash Assembler.
 * Runs identically in browser Web Workers / main thread and Node.js.
 */

export const FLASH_8MB_BYTES = 8 * 1024 * 1024;
const ESP_IMAGE_MAGIC = 0xe9;
const ESP_APP_DESC_MAGIC = 0xabcd5432;
const ESP_PARTITION_MAGIC_0 = 0xaa;
const ESP_PARTITION_MAGIC_1 = 0x50;

const FLASH_MODES = {
  0x00: "QIO",
  0x01: "QOUT",
  0x02: "DIO",
  0x03: "DOUT",
};

const FLASH_FREQS = {
  0x00: "40 MHz",
  0x01: "26 MHz",
  0x02: "20 MHz",
  0x0f: "80 MHz",
};

const FLASH_SIZES = {
  0x00: "1 MB",
  0x01: "2 MB",
  0x02: "4 MB",
  0x03: "8 MB",
  0x04: "16 MB",
};

function readCString(bytes, offset, maxLen) {
  let end = offset;
  const limit = Math.min(bytes.length, offset + maxLen);
  while (end < limit && bytes[end] !== 0) end++;
  return new TextDecoder("utf-8", { fatal: false }).decode(bytes.subarray(offset, end)).trim();
}

function parseAppDescAt(bytes, baseOffset) {
  // esp_image_header_t (24 bytes) + esp_image_segment_header_t (8 bytes) = offset + 32 (0x20)
  const descOff = baseOffset + 0x20;
  if (descOff + 256 > bytes.length) return null;
  const dv = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const magic = dv.getUint32(descOff, true);
  if (magic !== ESP_APP_DESC_MAGIC) return null;
  return {
    secureVersion: dv.getUint32(descOff + 4, true),
    version: readCString(bytes, descOff + 16, 32),
    projectName: readCString(bytes, descOff + 48, 32),
    time: readCString(bytes, descOff + 80, 16),
    date: readCString(bytes, descOff + 96, 16),
    idfVer: readCString(bytes, descOff + 112, 32),
  };
}

function parsePartitionTableAt(bytes, tableOffset = 0x8000) {
  if (tableOffset + 32 > bytes.length) return null;
  if (
    bytes[tableOffset] !== ESP_PARTITION_MAGIC_0 ||
    bytes[tableOffset + 1] !== ESP_PARTITION_MAGIC_1
  ) {
    return null;
  }
  const dv = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const partitions = [];
  for (let i = 0; i < 96; i++) {
    const off = tableOffset + i * 32;
    if (off + 32 > bytes.length) break;
    const m0 = bytes[off];
    const m1 = bytes[off + 1];
    if (m0 === 0xeb && m1 === 0xeb) break; // MD5 footer row
    if (m0 !== ESP_PARTITION_MAGIC_0 || m1 !== ESP_PARTITION_MAGIC_1) break;
    partitions.push({
      type: bytes[off + 2],
      subtype: bytes[off + 3],
      offset: dv.getUint32(off + 4, true),
      size: dv.getUint32(off + 8, true),
      name: readCString(bytes, off + 12, 16),
      flags: dv.getUint32(off + 28, true),
    });
  }
  return partitions.length > 0 ? partitions : null;
}

export function inspectEsp32Bin(input) {
  const bytes = input instanceof Uint8Array ? input : new Uint8Array(input);
  if (bytes.length < 32) {
    return {
      valid: false,
      kind: "invalid",
      error: "File is too small to be an ESP32-S3 firmware image (< 32 bytes).",
      flashModeByte: -1,
      qioBootTrap: false,
    };
  }
  if (bytes[0] !== ESP_IMAGE_MAGIC) {
    return {
      valid: false,
      kind: "invalid",
      error: `Invalid ESP32 image magic 0x${bytes[0].toString(16).padStart(2, "0")} (expected 0xE9).`,
      flashModeByte: -1,
      qioBootTrap: false,
    };
  }

  const dv = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const chipId = dv.getUint16(12, true);
  if (chipId !== 0x0009) {
    return {
      valid: false,
      kind: "invalid",
      error: `Unsupported ESP chip_id 0x${chipId.toString(16).padStart(4, "0")} (Cardputer ADV requires ESP32-S3 chip_id 0x0009).`,
      flashModeByte: -1,
      qioBootTrap: false,
    };
  }

  const flashModeByte = bytes[2];
  const sizeFreqByte = bytes[3];
  const flashModeName = FLASH_MODES[flashModeByte] || `0x${flashModeByte.toString(16)}`;
  const flashFreqName = FLASH_FREQS[sizeFreqByte & 0x0f] || "Unknown";
  const flashSizeName = FLASH_SIZES[(sizeFreqByte >> 4) & 0x0f] || "Unknown";

  const partitions = parsePartitionTableAt(bytes, 0x8000);
  const isMerged = Boolean(partitions && bytes.length > 0x10020 && bytes[0x10000] === ESP_IMAGE_MAGIC);

  if (isMerged) {
    const appPart = partitions.find((p) => p.type === 0x00) || { offset: 0x10000 };
    const appDesc =
      parseAppDescAt(bytes, appPart.offset) || parseAppDescAt(bytes, 0x10000) || undefined;
    return {
      valid: true,
      kind: "merged",
      sizeBytes: bytes.length,
      flashModeByte,
      flashModeName,
      flashFreqName,
      flashSizeName,
      // ESP32-S3 1st-stage ROM loads offset 0x0 in DIO (0x02); 0x00 (QIO) causes ets_loader.c 78 boot loop!
      qioBootTrap: flashModeByte === 0x00,
      partitions,
      appDesc,
    };
  }

  const appDesc = parseAppDescAt(bytes, 0x0) || undefined;
  if (!appDesc) {
    return {
      valid: false,
      kind: "invalid",
      error:
        "Binary lacks partition table @ 0x8000 (merged 0x0 image) and lacks esp_app_desc_t magic 0xABCD5432 @ 0x20 (bare bootloader or non-app image).",
      flashModeByte,
      qioBootTrap: false,
    };
  }
  return {
    valid: true,
    kind: "app",
    sizeBytes: bytes.length,
    flashModeByte,
    flashModeName,
    flashFreqName,
    flashSizeName,
    qioBootTrap: false,
    appDesc,
  };
}

export function assembleFlash8Mb(input, opts = {}) {
  const bytes = input instanceof Uint8Array ? input : new Uint8Array(input);
  const info = inspectEsp32Bin(bytes);
  if (!info.valid) {
    throw new Error(info.error || "Invalid ESP32-S3 binary image");
  }
  if (bytes.length > FLASH_8MB_BYTES) {
    throw new Error(`Binary size (${bytes.length} B) exceeds 8 MB flash capacity`);
  }

  const out = new Uint8Array(FLASH_8MB_BYTES);
  out.fill(0xff);

  if (info.kind === "merged") {
    out.set(bytes, 0);
    if (opts.fixQioBootTrap && out[2] === 0x00) {
      out[2] = 0x02; // Restore DIO 1st-stage ROM header
    }
    return out;
  }

  // App-only binary -> place bootloader @ 0x0, partitions @ 0x8000, app @ 0x10000
  if (opts.bootloaderBin) {
    const boot =
      opts.bootloaderBin instanceof Uint8Array
        ? opts.bootloaderBin
        : new Uint8Array(opts.bootloaderBin);
    out.set(boot, 0x0000);
    if (out[2] === 0x00) out[2] = 0x02;
  }
  if (opts.partitionsBin) {
    const part =
      opts.partitionsBin instanceof Uint8Array
        ? opts.partitionsBin
        : new Uint8Array(opts.partitionsBin);
    out.set(part, 0x8000);
  }
  if (0x10000 + bytes.length > FLASH_8MB_BYTES) {
    throw new Error(`Application image (${bytes.length} B) overflows 8 MB flash at 0x10000`);
  }
  out.set(bytes, 0x10000);
  return out;
}
