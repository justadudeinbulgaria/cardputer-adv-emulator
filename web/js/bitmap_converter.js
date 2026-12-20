/**
 * Client-side 240x135 RGB565 <-> 16/24/32-bit BMP & RGBA Bitmap Converter.
 * Renders user-dropped images onto the Cardputer ADV 16-bit RGB565 screen on the user's PC
 * and exports pixel-exact 97,254-byte 24-bit .bmp screenshots matching BruceMod's Fn+S output.
 */

export const CARDPUTER_WIDTH = 240;
export const CARDPUTER_HEIGHT = 135;
const MAX_BMP_DIMENSION = 4096;

export function rgb888To565(r, g, b) {
  return (((r & 0xf8) << 8) | ((g & 0xfc) << 3) | ((b & 0xf8) >>> 3)) & 0xffff;
}

export function rgb565To888(v) {
  const r5 = (v >>> 11) & 0x1f;
  const g6 = (v >>> 5) & 0x3f;
  const b5 = v & 0x1f;
  return [
    (r5 << 3) | (r5 >>> 2),
    (g6 << 2) | (g6 >>> 4),
    (b5 << 3) | (b5 >>> 2),
  ];
}

function rgb555To888(v) {
  const r5 = (v >>> 10) & 0x1f;
  const g5 = (v >>> 5) & 0x1f;
  const b5 = v & 0x1f;
  return [
    (r5 << 3) | (r5 >>> 2),
    (g5 << 3) | (g5 >>> 2),
    (b5 << 3) | (b5 >>> 2),
  ];
}

function extractMaskedChannel(val, mask) {
  const m = mask >>> 0;
  if (m === 0) return 0;
  let shift = 0;
  while (((m >>> shift) & 1) === 0 && shift < 32) shift++;
  const maxVal = m >>> shift;
  const raw = (val >>> shift) & maxVal;
  return Math.round((raw * 255) / maxVal);
}

export function rgbaToRgb565(
  rgba,
  srcW,
  srcH,
  dstW = CARDPUTER_WIDTH,
  dstH = CARDPUTER_HEIGHT
) {
  const out = new Uint16Array(dstW * dstH);
  if (srcW <= 0 || srcH <= 0 || rgba.length < srcW * srcH * 4) return out;

  const scale = Math.min(dstW / srcW, dstH / srcH);
  const fitW = Math.max(1, Math.round(srcW * scale));
  const fitH = Math.max(1, Math.round(srcH * scale));
  const offX = Math.floor((dstW - fitW) / 2);
  const offY = Math.floor((dstH - fitH) / 2);

  for (let y = 0; y < fitH; y++) {
    const sy = Math.min(srcH - 1, Math.floor((y * srcH) / fitH));
    for (let x = 0; x < fitW; x++) {
      const sx = Math.min(srcW - 1, Math.floor((x * srcW) / fitW));
      const si = (sy * srcW + sx) * 4;
      const a = rgba[si + 3];
      const r = Math.round((rgba[si] * a) / 255);
      const g = Math.round((rgba[si + 1] * a) / 255);
      const b = Math.round((rgba[si + 2] * a) / 255);
      out[(offY + y) * dstW + (offX + x)] = rgb888To565(r, g, b);
    }
  }
  return out;
}

export function decodeBmpToRgb565(
  input,
  dstW = CARDPUTER_WIDTH,
  dstH = CARDPUTER_HEIGHT
) {
  const bytes = input instanceof Uint8Array ? input : new Uint8Array(input);
  if (bytes.length < 54 || bytes[0] !== 0x42 || bytes[1] !== 0x4d) {
    throw new Error("Invalid BMP header (missing 'BM' signature)");
  }
  const dv = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const pixelOffset = dv.getUint32(10, true);
  const dibSize = dv.getUint32(14, true);
  const width = dv.getInt32(18, true);
  const rawHeight = dv.getInt32(22, true);
  const bpp = dv.getUint16(28, true);
  const compression = dv.getUint32(30, true);

  if (
    width <= 0 ||
    rawHeight === 0 ||
    rawHeight === -2147483648 ||
    width > MAX_BMP_DIMENSION ||
    Math.abs(rawHeight) > MAX_BMP_DIMENSION
  ) {
    throw new Error(`Unsupported BMP dimensions (${width}x${rawHeight})`);
  }
  if ((bpp !== 24 && bpp !== 32 && bpp !== 16) || (compression !== 0 && compression !== 3 && compression !== 6)) {
    throw new Error(`Unsupported BMP format (${bpp} bpp, compression=${compression})`);
  }

  let rMask = bpp === 16 ? (compression === 3 ? 0xf800 : 0x7c00) : 0x00ff0000;
  let gMask = bpp === 16 ? (compression === 3 ? 0x07e0 : 0x03e0) : 0x0000ff00;
  let bMask = bpp === 16 ? 0x001f : 0x000000ff;
  let aMask = 0;

  if (compression === 3 || compression === 6) {
    const maskOff = 54;
    if (bytes.length >= maskOff + 12) {
      rMask = dv.getUint32(maskOff, true);
      gMask = dv.getUint32(maskOff + 4, true);
      bMask = dv.getUint32(maskOff + 8, true);
      if ((dibSize >= 56 || compression === 6) && bytes.length >= maskOff + 16) {
        aMask = dv.getUint32(maskOff + 12, true);
      }
    }
  }

  const topDown = rawHeight < 0;
  const height = Math.abs(rawHeight);
  const bytesPerPixel = bpp / 8;
  const rowStride = Math.floor((width * bpp + 31) / 32) * 4;
  const rgba = new Uint8Array(width * height * 4);
  let anyNonZeroAlpha = false;

  for (let y = 0; y < height; y++) {
    const srcRow = topDown ? y : height - 1 - y;
    const rowOff = pixelOffset + srcRow * rowStride;
    for (let x = 0; x < width; x++) {
      const pxOff = rowOff + x * bytesPerPixel;
      if (pxOff + bytesPerPixel > bytes.length) break;
      const di = (y * width + x) * 4;
      if (bpp === 24) {
        rgba[di + 0] = bytes[pxOff + 2];
        rgba[di + 1] = bytes[pxOff + 1];
        rgba[di + 2] = bytes[pxOff + 0];
        rgba[di + 3] = 255;
        anyNonZeroAlpha = true;
      } else if (bpp === 32) {
        if (compression === 3 || compression === 6) {
          const v32 = dv.getUint32(pxOff, true);
          rgba[di + 0] = extractMaskedChannel(v32, rMask);
          rgba[di + 1] = extractMaskedChannel(v32, gMask);
          rgba[di + 2] = extractMaskedChannel(v32, bMask);
          const a = aMask ? extractMaskedChannel(v32, aMask) : 255;
          rgba[di + 3] = a;
          if (a !== 0) anyNonZeroAlpha = true;
        } else {
          // Standard 32-bit BI_RGB (BGRX or BGRA): if any pixel has alpha > 0, honor BGRA;
          // if all bytes[pxOff+3] are 0x00 (Windows Paint / ffmpeg / Pillow BGRX), normalize to 255 below!
          rgba[di + 0] = bytes[pxOff + 2];
          rgba[di + 1] = bytes[pxOff + 1];
          rgba[di + 2] = bytes[pxOff + 0];
          const a = bytes[pxOff + 3];
          rgba[di + 3] = a;
          if (a !== 0) anyNonZeroAlpha = true;
        }
      } else {
        const v16 = dv.getUint16(pxOff, true);
        if (compression === 3 || compression === 6) {
          rgba[di + 0] = extractMaskedChannel(v16, rMask);
          rgba[di + 1] = extractMaskedChannel(v16, gMask);
          rgba[di + 2] = extractMaskedChannel(v16, bMask);
          rgba[di + 3] = aMask ? extractMaskedChannel(v16, aMask) : 255;
        } else {
          const [r, g, b] = rgb555To888(v16);
          rgba[di + 0] = r;
          rgba[di + 1] = g;
          rgba[di + 2] = b;
          rgba[di + 3] = 255;
        }
        anyNonZeroAlpha = true;
      }
    }
  }

  // Windows 32-bit BI_RGB (BGRX) stores 0x00 in the reserved 4th byte across all pixels
  if (bpp === 32 && !anyNonZeroAlpha) {
    for (let i = 3; i < rgba.length; i += 4) {
      rgba[i] = 255;
    }
  }

  return {
    width,
    height,
    rgb565: rgbaToRgb565(rgba, width, height, dstW, dstH),
  };
}

export function encodeRgb565ToBmp(
  rgb565,
  width = CARDPUTER_WIDTH,
  height = CARDPUTER_HEIGHT
) {
  const rowStride = Math.floor((width * 24 + 31) / 32) * 4;
  const pixelBytes = rowStride * height;
  const totalBytes = 54 + pixelBytes;
  const out = new Uint8Array(totalBytes);
  const dv = new DataView(out.buffer);

  out[0] = 0x42; // 'B'
  out[1] = 0x4d; // 'M'
  dv.setUint32(2, totalBytes, true);
  dv.setUint32(10, 54, true);
  dv.setUint32(14, 40, true);
  dv.setInt32(18, width, true);
  dv.setInt32(22, height, true);
  dv.setUint16(26, 1, true);
  dv.setUint16(28, 24, true);
  dv.setUint32(30, 0, true);
  dv.setUint32(34, pixelBytes, true);
  dv.setInt32(38, 2835, true);
  dv.setInt32(42, 2835, true);

  for (let y = 0; y < height; y++) {
    const dstRow = height - 1 - y;
    const rowOff = 54 + dstRow * rowStride;
    for (let x = 0; x < width; x++) {
      const [r, g, b] = rgb565To888(rgb565[y * width + x] || 0);
      const pxOff = rowOff + x * 3;
      out[pxOff + 0] = b;
      out[pxOff + 1] = g;
      out[pxOff + 2] = r;
    }
  }
  return out;
}
