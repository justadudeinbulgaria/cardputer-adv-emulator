/**
 * Client-side 240x135 RGB565 <-> 24/32-bit BMP & RGBA Bitmap Converter.
 * Renders user-dropped images onto the Cardputer ADV 16-bit RGB565 screen on the user's PC
 * and exports pixel-exact 97,254-byte 24-bit .bmp screenshots matching BruceMod's Fn+S output.
 */

export const CARDPUTER_WIDTH = 240;
export const CARDPUTER_HEIGHT = 135;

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

export function rgbaToRgb565(
  rgba,
  srcW,
  srcH,
  dstW = CARDPUTER_WIDTH,
  dstH = CARDPUTER_HEIGHT
) {
  const out = new Uint16Array(dstW * dstH);
  if (srcW <= 0 || srcH <= 0 || rgba.length < srcW * srcH * 4) return out;

  // Aspect-fit centered letterboxing onto dstW x dstH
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
  const width = dv.getInt32(18, true);
  const rawHeight = dv.getInt32(22, true);
  const bpp = dv.getUint16(28, true);
  const compression = dv.getUint32(30, true);

  if (width <= 0 || rawHeight === 0) {
    throw new Error(`Unsupported BMP dimensions (${width}x${rawHeight})`);
  }
  if ((bpp !== 24 && bpp !== 32 && bpp !== 16) || (compression !== 0 && compression !== 3)) {
    throw new Error(`Unsupported BMP format (${bpp} bpp, compression=${compression})`);
  }

  const topDown = rawHeight < 0;
  const height = Math.abs(rawHeight);
  const bytesPerPixel = bpp / 8;
  const rowStride = Math.floor((width * bpp + 31) / 32) * 4;
  const rgba = new Uint8Array(width * height * 4);

  for (let y = 0; y < height; y++) {
    const srcRow = topDown ? y : height - 1 - y;
    const rowOff = pixelOffset + srcRow * rowStride;
    for (let x = 0; x < width; x++) {
      const pxOff = rowOff + x * bytesPerPixel;
      if (pxOff + bytesPerPixel > bytes.length) break;
      const di = (y * width + x) * 4;
      if (bpp === 24 || bpp === 32) {
        rgba[di + 0] = bytes[pxOff + 2]; // R
        rgba[di + 1] = bytes[pxOff + 1]; // G
        rgba[di + 2] = bytes[pxOff + 0]; // B
        rgba[di + 3] = bpp === 32 ? bytes[pxOff + 3] : 255;
      } else {
        const v16 = dv.getUint16(pxOff, true);
        const [r, g, b] = rgb565To888(v16);
        rgba[di + 0] = r;
        rgba[di + 1] = g;
        rgba[di + 2] = b;
        rgba[di + 3] = 255;
      }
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
  dv.setInt32(22, height, true); // standard bottom-up 24-bit BMP matching BruceMod screen_capture.cpp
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
