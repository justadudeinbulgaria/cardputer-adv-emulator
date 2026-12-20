/**
 * Client-side MBR/FAT32 Virtual MicroSD Image Builder & Disk Signature Inspector.
 * Packs loose /bruce/* files dropped in the browser into a mountable FAT32 .img for QEMU.
 */

const SECTOR_SIZE = 512;

function asciiBytes(str, padLen = 0, padChar = " ") {
  const s = padLen > 0 ? str.slice(0, padLen).padEnd(padLen, padChar) : str;
  const out = new Uint8Array(s.length);
  for (let i = 0; i < s.length; i++) out[i] = s.charCodeAt(i) & 0x7f;
  return out;
}

export function inspectDiskImage(input) {
  const bytes = input instanceof Uint8Array ? input : new Uint8Array(input);
  if (bytes.length < 512) {
    return { fsType: "Too Small / Invalid", sizeBytes: bytes.length };
  }
  const td = new TextDecoder("ascii", { fatal: false });
  const oem0 = td.decode(bytes.subarray(3, 11));
  if (oem0 === "EXFAT   ") return { fsType: "exFAT", sizeBytes: bytes.length };
  if (oem0 === "NTFS    ") return { fsType: "NTFS", sizeBytes: bytes.length };

  if (bytes.length >= 1024 && td.decode(bytes.subarray(512, 520)) === "EFI PART") {
    return { fsType: "GPT", sizeBytes: bytes.length };
  }
  if (bytes[450] === 0xee) {
    return { fsType: "GPT", sizeBytes: bytes.length };
  }

  const dv = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  let vbrOff = 0;
  if (bytes[510] === 0x55 && bytes[511] === 0xaa) {
    const partType = bytes[450];
    const lbaStart = dv.getUint32(454, true);
    if (
      (partType === 0x0b || partType === 0x0c || partType === 0x0e || partType === 0x06) &&
      lbaStart > 0 &&
      (lbaStart + 1) * 512 <= bytes.length
    ) {
      vbrOff = lbaStart * 512;
    } else if (partType === 0x07) {
      return { fsType: "exFAT/NTFS", sizeBytes: bytes.length };
    }
  }

  const vbr = bytes.subarray(vbrOff, vbrOff + 512);
  if (vbr.length === 512 && vbr[510] === 0x55 && vbr[511] === 0xaa) {
    const oem = td.decode(vbr.subarray(3, 11));
    if (oem === "EXFAT   ") return { fsType: "exFAT", sizeBytes: bytes.length };
    if (td.decode(vbr.subarray(82, 87)) === "FAT32") {
      return { fsType: "FAT32", sizeBytes: bytes.length };
    }
    if (td.decode(vbr.subarray(54, 57)) === "FAT") {
      return { fsType: "FAT16", sizeBytes: bytes.length };
    }
  }

  let allZero = true;
  for (let i = 0; i < Math.min(bytes.length, 4096); i++) {
    if (bytes[i] !== 0 && bytes[i] !== 0xff) {
      allZero = false;
      break;
    }
  }
  return { fsType: allZero ? "Blank/RAW" : "Unknown/RAW", sizeBytes: bytes.length };
}

function makeShort83(name, usedSet) {
  const dot = name.startsWith(".") ? -1 : name.lastIndexOf(".");
  const rawStem = dot >= 0 ? name.slice(0, dot) : name;
  const rawExt = dot >= 0 ? name.slice(dot + 1) : "";
  const cleanStem = rawStem.toUpperCase().replace(/[^A-Z0-9_-]/g, "") || "FILE";
  const cleanExt = rawExt.toUpperCase().replace(/[^A-Z0-9_-]/g, "").slice(0, 3);

  let cand = cleanStem.slice(0, 8).padEnd(8, " ") + cleanExt.padEnd(3, " ");
  if (cleanStem.length <= 8 && !usedSet.has(cand)) {
    usedSet.add(cand);
    return cand;
  }
  for (let n = 1; n < 999; n++) {
    const suf = `~${n}`;
    cand = (cleanStem.slice(0, 8 - suf.length) + suf).padEnd(8, " ") + cleanExt.padEnd(3, " ");
    if (!usedSet.has(cand)) {
      usedSet.add(cand);
      return cand;
    }
  }
  throw new Error(`Cannot allocate 8.3 name for ${name}`);
}

function lfnChecksum(short11Str) {
  let sum = 0;
  for (let i = 0; i < 11; i++) {
    sum = (((sum & 1) << 7) + (sum >> 1) + short11Str.charCodeAt(i)) & 0xff;
  }
  return sum;
}

function encodeLfnEntries(name, short11Str) {
  const stem = short11Str.slice(0, 8).trimEnd();
  const ext = short11Str.slice(8, 11).trimEnd();
  const canonical = ext ? `${stem}.${ext}` : stem;
  if (name === canonical) return [];

  const chars = [];
  for (let i = 0; i < name.length; i++) chars.push(name.charCodeAt(i));
  chars.push(0x0000);
  while (chars.length % 13 !== 0) chars.push(0xffff);

  const chk = lfnChecksum(short11Str);
  const total = chars.length / 13;
  const entries = [];
  for (let seq = total; seq >= 1; seq--) {
    const slice = chars.slice((seq - 1) * 13, seq * 13);
    const ent = new Uint8Array(32);
    const dv = new DataView(ent.buffer);
    ent[0] = seq | (seq === total ? 0x40 : 0x00);
    for (let i = 0; i < 5; i++) dv.setUint16(1 + i * 2, slice[i], true);
    ent[11] = 0x0f;
    ent[12] = 0x00;
    ent[13] = chk;
    for (let i = 0; i < 6; i++) dv.setUint16(14 + i * 2, slice[5 + i], true);
    dv.setUint16(26, 0, true);
    for (let i = 0; i < 2; i++) dv.setUint16(28 + i * 2, slice[11 + i], true);
    entries.push(ent);
  }
  return entries;
}

function makeSfnEntry(short11Str, attr, cluster, size) {
  const ent = new Uint8Array(32);
  const dv = new DataView(ent.buffer);
  ent.set(asciiBytes(short11Str, 11), 0);
  ent[11] = attr;
  const dosTime = (12 << 11) | (0 << 5) | 0;
  const dosDate = ((2026 - 1980) << 9) | (6 << 5) | 20;
  dv.setUint16(14, dosTime, true);
  dv.setUint16(16, dosDate, true);
  dv.setUint16(18, dosDate, true);
  dv.setUint16(20, (cluster >>> 16) & 0xffff, true);
  dv.setUint16(22, dosTime, true);
  dv.setUint16(24, dosDate, true);
  dv.setUint16(26, cluster & 0xffff, true);
  dv.setUint32(28, size >>> 0, true);
  return ent;
}

export function buildFat32Image(files = [], sizeMb = 64, label = "BRUCEMOD") {
  const effectiveMb = Math.max(36, sizeMb | 0);
  const totalSectors = (effectiveMb * 1024 * 1024) / SECTOR_SIZE;
  const partStart = 2048;
  const partSectors = totalSectors - partStart;
  const secPerClus = 1; // 512 B clusters -> >= 66k clusters for 36 MB (true FAT32!)
  const rsvdSecCnt = 32;
  const numFats = 2;
  const fatSz32 = Math.ceil(((partSectors - rsvdSecCnt) * 4) / SECTOR_SIZE / secPerClus) + 8;
  const dataStartLba = partStart + rsvdSecCnt + numFats * fatSz32;
  const clusterBytes = secPerClus * SECTOR_SIZE;

  const img = new Uint8Array(totalSectors * SECTOR_SIZE);
  const dv = new DataView(img.buffer);

  // 1. MBR at LBA 0
  img[446 + 0] = 0x80;
  img[446 + 4] = 0x0c; // FAT32 LBA
  dv.setUint32(446 + 8, partStart, true);
  dv.setUint32(446 + 12, partSectors, true);
  img[510] = 0x55;
  img[511] = 0xaa;

  // 2. FAT32 VBR at partStart & backup at partStart + 6
  const writeVbr = (lba) => {
    const off = lba * SECTOR_SIZE;
    img.set([0xeb, 0x58, 0x90], off);
    img.set(asciiBytes("MSWIN4.1", 8), off + 3);
    dv.setUint16(off + 11, SECTOR_SIZE, true);
    img[off + 13] = secPerClus;
    dv.setUint16(off + 14, rsvdSecCnt, true);
    img[off + 16] = numFats;
    dv.setUint16(off + 17, 0, true);
    dv.setUint16(off + 19, 0, true);
    img[off + 21] = 0xf8;
    dv.setUint16(off + 22, 0, true);
    dv.setUint16(off + 24, 63, true);
    dv.setUint16(off + 26, 255, true);
    dv.setUint32(off + 28, partStart, true);
    dv.setUint32(off + 32, partSectors, true);
    dv.setUint32(off + 36, fatSz32, true);
    dv.setUint16(off + 40, 0, true);
    dv.setUint16(off + 42, 0, true);
    dv.setUint32(off + 44, 2, true); // RootClus = 2
    dv.setUint16(off + 48, 1, true); // FSInfo
    dv.setUint16(off + 50, 6, true); // BkBootSec
    img[off + 64] = 0x80;
    img[off + 66] = 0x29;
    dv.setUint32(off + 67, 0x20261220, true);
    img.set(asciiBytes(label.toUpperCase(), 11), off + 71);
    img.set(asciiBytes("FAT32   ", 8), off + 82);
    img[off + 510] = 0x55;
    img[off + 511] = 0xaa;
  };
  writeVbr(partStart);
  writeVbr(partStart + 6);

  // Build directory tree from files[]
  const rootNode = { dirs: new Map(), files: [] };
  for (const f of files) {
    const clean = String(f.path || "")
      .replace(/\\/g, "/")
      .split("/")
      .filter((p) => p && p !== "." && p !== "..");
    if (clean.length === 0) continue;
    let cur = rootNode;
    for (let i = 0; i < clean.length - 1; i++) {
      if (!cur.dirs.has(clean[i])) cur.dirs.set(clean[i], { dirs: new Map(), files: [] });
      cur = cur.dirs.get(clean[i]);
    }
    const bytes = f.data instanceof Uint8Array ? f.data : new Uint8Array(f.data || []);
    cur.files.push({ name: clean[clean.length - 1], data: bytes });
  }

  // FAT allocator
  const totalClusters = Math.floor((totalSectors - dataStartLba) / secPerClus);
  const fat = new Uint32Array(totalClusters + 2);
  fat[0] = 0x0ffffff8;
  fat[1] = 0x0fffffff;
  let nextClus = 3; // Cluster 2 reserved for root

  const allocChain = (byteLen) => {
    const count = Math.max(1, Math.ceil(byteLen / clusterBytes));
    const first = nextClus;
    for (let i = 0; i < count; i++) {
      const c = nextClus++;
      fat[c] = i === count - 1 ? 0x0fffffff : c + 1;
    }
    return { first, count };
  };

  const writeChainData = (firstClus, payload) => {
    let c = firstClus;
    let off = 0;
    while (c >= 2 && c < 0x0ffffff8 && off < payload.length) {
      const dstOff = (dataStartLba + (c - 2) * secPerClus) * SECTOR_SIZE;
      const chunk = payload.subarray(off, Math.min(payload.length, off + clusterBytes));
      img.set(chunk, dstOff);
      off += chunk.length;
      c = fat[c];
    }
  };

  const serializeDir = (node, selfClus, parentClus, isRoot) => {
    const chunks = [];
    const used = new Set();
    if (isRoot) {
      chunks.push(makeSfnEntry(label.toUpperCase().padEnd(11, " "), 0x08, 0, 0));
    } else {
      chunks.push(makeSfnEntry(".          ", 0x10, selfClus, 0));
      chunks.push(makeSfnEntry("..         ", 0x10, parentClus === 2 ? 0 : parentClus, 0));
    }

    const subAllocations = [];
    for (const [dirName, subNode] of node.dirs.entries()) {
      const short11 = makeShort83(dirName, used);
      for (const lfn of encodeLfnEntries(dirName, short11)) chunks.push(lfn);
      // Pre-allocate 4 KB (8 sectors) for subdirectory entries
      const chain = allocChain(4096);
      chunks.push(makeSfnEntry(short11, 0x10, chain.first, 0));
      subAllocations.push({ subNode, clus: chain.first });
    }

    for (const file of node.files) {
      const short11 = makeShort83(file.name, used);
      for (const lfn of encodeLfnEntries(file.name, short11)) chunks.push(lfn);
      let first = 0;
      if (file.data.length > 0) {
        const chain = allocChain(file.data.length);
        first = chain.first;
        writeChainData(first, file.data);
      }
      chunks.push(makeSfnEntry(short11, 0x20, first, file.data.length));
    }

    const raw = new Uint8Array(chunks.length * 32);
    chunks.forEach((ent, idx) => raw.set(ent, idx * 32));

    if (isRoot) {
      const needed = Math.max(1, Math.ceil(raw.length / clusterBytes));
      let prev = 2;
      for (let i = 1; i < needed; i++) {
        const c = nextClus++;
        fat[prev] = c;
        prev = c;
      }
      fat[prev] = 0x0fffffff;
      writeChainData(2, raw);
    } else {
      writeChainData(selfClus, raw);
    }

    for (const sub of subAllocations) {
      serializeDir(sub.subNode, sub.clus, selfClus, false);
    }
  };

  serializeDir(rootNode, 2, 0, true);

  // FSInfo at partStart + 1 & backup + 7
  const freeClusters = Math.max(0, totalClusters - (nextClus - 2));
  for (const fsInfoLba of [partStart + 1, partStart + 7]) {
    const off = fsInfoLba * SECTOR_SIZE;
    dv.setUint32(off + 0, 0x41615252, true);
    dv.setUint32(off + 484, 0x61417272, true);
    dv.setUint32(off + 488, freeClusters, true);
    dv.setUint32(off + 492, nextClus, true);
    dv.setUint32(off + 508, 0xaa550000, true);
  }

  // Write both FAT copies
  for (let fIdx = 0; fIdx < numFats; fIdx++) {
    const fatBase = (partStart + rsvdSecCnt + fIdx * fatSz32) * SECTOR_SIZE;
    for (let c = 0; c < nextClus; c++) {
      dv.setUint32(fatBase + c * 4, fat[c] >>> 0, true);
    }
  }

  return img;
}
