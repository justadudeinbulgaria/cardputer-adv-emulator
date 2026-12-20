"""ESP32-S3 8 MB flash image assembler and pure-Python FAT32 MicroSD image builder."""

from __future__ import annotations

import datetime
import struct
from pathlib import Path

FLASH_8MB_BYTES = 8 * 1024 * 1024
SECTOR_SIZE = 512


def _find_boot_app0() -> Path | None:
    candidates = [
        Path.home() / ".platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin",
        Path("/var/root/.platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin"),
    ]
    for c in candidates:
        if c.exists():
            return c
    return None


def build_flash_8mb(
    source_bin: str | Path,
    out_flash: str | Path,
    littlefs_bin: str | Path | None = None,
    fix_qio_boot_trap: bool = True,
) -> Path:
    """Build an 8 MB (0x800000) QIO flash image padded with 0xFF.

    Accepts either:
      - A merged flash image starting at offset 0x00000 (detected via 0xAA 0x50 partition magic at 0x8000)
      - An application-only PlatformIO `firmware.bin` (assembling sibling or bundled `bootloader.bin` @ 0x0,
        `partitions.bin` @ 0x8000, `boot_app0.bin` @ 0xE000, and `firmware.bin` @ 0x10000).
    """
    src = Path(source_bin)
    if not src.exists():
        raise FileNotFoundError(f"Firmware binary not found: {src}")
    out = Path(out_flash)
    out.parent.mkdir(parents=True, exist_ok=True)

    data = src.read_bytes()
    if len(data) < 32 or data[0] != 0xE9:
        raise ValueError(f"Invalid ESP32-S3 binary {src.name} (expected 0xE9 magic byte)")
    if len(data) > FLASH_8MB_BYTES:
        raise ValueError(f"Source binary ({len(data)} bytes) exceeds 8 MB flash size")

    image = bytearray(b"\xff" * FLASH_8MB_BYTES)
    is_merged = len(data) > 0x10000 and data[0x8000:0x8002] == b"\xaa\x50"

    if is_merged:
        image[0 : len(data)] = data
    else:
        bundled_boot_dir = Path(__file__).resolve().parents[2] / "web" / "assets" / "boot"
        bootloader = src.parent / "bootloader.bin"
        if not bootloader.exists():
            bootloader = bundled_boot_dir / "bootloader.bin"
        partitions = src.parent / "partitions.bin"
        if not partitions.exists():
            partitions = bundled_boot_dir / "partitions.bin"
        if bootloader.exists():
            b_bytes = bootloader.read_bytes()
            image[0x0000 : 0x0000 + len(b_bytes)] = b_bytes
        if partitions.exists():
            p_bytes = partitions.read_bytes()
            image[0x8000 : 0x8000 + len(p_bytes)] = p_bytes
        boot_app0 = _find_boot_app0()
        if boot_app0 is not None:
            a_bytes = boot_app0.read_bytes()
            image[0xE000 : 0xE000 + len(a_bytes)] = a_bytes
        if 0x10000 + len(data) > FLASH_8MB_BYTES:
            raise ValueError(f"App binary ({len(data)} bytes) overflows 8 MB flash @ 0x10000")
        image[0x10000 : 0x10000 + len(data)] = data

    # ESP32-S3 1st-stage ROM requires DIO (0x02) at offset 0x0002; 0x00 (QIO) triggers ets_loader.c 78 boot loop
    if fix_qio_boot_trap and image[0] == 0xE9 and image[2] == 0x00:
        image[2] = 0x02

    if littlefs_bin is not None:
        lfs = Path(littlefs_bin)
        if not lfs.exists():
            raise FileNotFoundError(f"LittleFS image not found: {lfs}")
        lfs_bytes = lfs.read_bytes()
        if len(lfs_bytes) > 0x300000:
            raise ValueError(f"LittleFS image ({len(lfs_bytes)} bytes) exceeds 0x300000 partition")
        image[0x4F0000 : 0x4F0000 + len(lfs_bytes)] = lfs_bytes

    out.write_bytes(image)
    return out


def _short_83_name(name: str, used: set[bytes]) -> bytes:
    clean = "".join(ch for ch in name.upper() if ch.isalnum() or ch in ("_", "-"))
    if "." in name and not name.startswith("."):
        stem_raw, _, ext_raw = name.rpartition(".")
        stem = "".join(ch for ch in stem_raw.upper() if ch.isalnum() or ch in ("_", "-")) or "FILE"
        ext = "".join(ch for ch in ext_raw.upper() if ch.isalnum() or ch in ("_", "-"))[:3]
    else:
        stem = clean or "FILE"
        ext = ""

    cand = f"{stem[:8]:<8}{ext:<3}".encode("ascii", errors="replace")
    if len(stem) <= 8 and cand not in used:
        used.add(cand)
        return cand

    for idx in range(1, 1000):
        suffix = f"~{idx}"
        s = stem[: 8 - len(suffix)] + suffix
        cand = f"{s:<8}{ext:<3}".encode("ascii", errors="replace")
        if cand not in used:
            used.add(cand)
            return cand
    raise RuntimeError(f"Could not allocate 8.3 name for {name!r}")


def _lfn_checksum(short11: bytes) -> int:
    chk = 0
    for b in short11:
        chk = (((chk & 1) << 7) + (chk >> 1) + b) & 0xFF
    return chk


def _encode_lfn_entries(name: str, short11: bytes) -> list[bytes]:
    # Always emit VFAT LFN entries when case/length differs from pure uppercase 8.3
    stem = short11[:8].decode("ascii").rstrip(" ")
    ext = short11[8:11].decode("ascii").rstrip(" ")
    canonical = f"{stem}.{ext}" if ext else stem
    if name == canonical:
        return []

    utf16 = [ord(c) for c in name] + [0x0000]
    while len(utf16) % 13 != 0:
        utf16.append(0xFFFF)

    chk = _lfn_checksum(short11)
    chunks = [utf16[i : i + 13] for i in range(0, len(utf16), 13)]
    entries: list[bytes] = []
    total = len(chunks)
    for seq_idx in range(total, 0, -1):
        chars = chunks[seq_idx - 1]
        ord_byte = seq_idx | (0x40 if seq_idx == total else 0x00)
        ent = bytearray(32)
        ent[0] = ord_byte
        struct.pack_into("<5H", ent, 1, *chars[0:5])
        ent[11] = 0x0F  # ATTR_LONG_NAME
        ent[12] = 0x00
        ent[13] = chk
        struct.pack_into("<6H", ent, 14, *chars[5:11])
        struct.pack_into("<H", ent, 26, 0)
        struct.pack_into("<2H", ent, 28, *chars[11:13])
        entries.append(bytes(ent))
    return entries


def _dos_datetime() -> tuple[int, int]:
    dt = datetime.datetime(2026, 6, 20, 12, 0, 0)
    dos_time = (dt.hour << 11) | (dt.minute << 5) | (dt.second // 2)
    dos_date = ((dt.year - 1980) << 9) | (dt.month << 5) | dt.day
    return dos_time, dos_date


def _sfn_entry(short11: bytes, attr: int, first_cluster: int, size: int) -> bytes:
    dos_time, dos_date = _dos_datetime()
    ent = bytearray(32)
    ent[0:11] = short11
    ent[11] = attr
    struct.pack_into("<H", ent, 14, dos_time)
    struct.pack_into("<H", ent, 16, dos_date)
    struct.pack_into("<H", ent, 18, dos_date)
    struct.pack_into("<H", ent, 20, (first_cluster >> 16) & 0xFFFF)
    struct.pack_into("<H", ent, 22, dos_time)
    struct.pack_into("<H", ent, 24, dos_date)
    struct.pack_into("<H", ent, 26, first_cluster & 0xFFFF)
    struct.pack_into("<I", ent, 28, size & 0xFFFFFFFF)
    return bytes(ent)


def build_fat32_sd_image(
    out_img: str | Path,
    size_mb: int = 64,
    seed_dir: str | Path | None = None,
) -> Path:
    """Create a deterministic MBR-partitioned FAT32 MicroSD image in pure Python (zero host mount)."""
    if size_mb < 36:
        raise ValueError("FAT32 SD image must be at least 36 MB (>= 65525 clusters at 1 sector/cluster)")

    out = Path(out_img)
    out.parent.mkdir(parents=True, exist_ok=True)

    total_sectors = (size_mb * 1024 * 1024) // SECTOR_SIZE
    part_start = 2048
    part_sectors = total_sectors - part_start
    spc = 1 if size_mb <= 128 else 4
    reserved_sectors = 32
    num_fats = 2

    # Compute sectors per FAT so all data clusters fit
    est_clusters = (part_sectors - reserved_sectors) // spc
    fat_sectors = ((est_clusters + 2) * 4 + SECTOR_SIZE - 1) // SECTOR_SIZE
    data_start_rel = reserved_sectors + num_fats * fat_sectors
    total_clusters = (part_sectors - data_start_rel) // spc
    if total_clusters < 65525:
        raise ValueError(f"Insufficient clusters ({total_clusters}) for FAT32; increase size_mb")

    cluster_bytes = spc * SECTOR_SIZE
    img = bytearray(total_sectors * SECTOR_SIZE)

    # 1. MBR at sector 0
    # Partition 1 entry @ 446: status=0x00, CHS start=(0,32,33), type=0x0C (FAT32 LBA), CHS end, LBA start, LBA count
    struct.pack_into(
        "<BBBBBBBBII",
        img,
        446,
        0x00,
        0x20,
        0x21,
        0x00,
        0x0C,
        0xFE,
        0xFF,
        0xFF,
        part_start,
        part_sectors,
    )
    img[510:512] = b"\x55\xaa"

    # 2. FAT32 VBR (BPB) at part_start
    vbr_off = part_start * SECTOR_SIZE
    vbr = bytearray(SECTOR_SIZE)
    vbr[0:3] = b"\xeb\x58\x90"
    vbr[3:11] = b"MSDOS5.0"
    struct.pack_into("<H", vbr, 11, SECTOR_SIZE)       # BytsPerSec
    vbr[13] = spc                                       # SecPerClus
    struct.pack_into("<H", vbr, 14, reserved_sectors)  # RsvdSecCnt
    vbr[16] = num_fats                                  # NumFATs
    struct.pack_into("<H", vbr, 17, 0)                  # RootEntCnt (0 for FAT32)
    struct.pack_into("<H", vbr, 19, 0)                  # TotSec16
    vbr[21] = 0xF8                                      # Media
    struct.pack_into("<H", vbr, 22, 0)                  # FATSz16
    struct.pack_into("<H", vbr, 24, 63)                 # SecPerTrk
    struct.pack_into("<H", vbr, 26, 255)                # NumHeads
    struct.pack_into("<I", vbr, 28, part_start)         # HiddSec
    struct.pack_into("<I", vbr, 32, part_sectors)       # TotSec32
    struct.pack_into("<I", vbr, 36, fat_sectors)        # FATSz32
    struct.pack_into("<H", vbr, 40, 0)                  # ExtFlags
    struct.pack_into("<H", vbr, 42, 0)                  # FSVer
    struct.pack_into("<I", vbr, 44, 2)                  # RootClus = 2
    struct.pack_into("<H", vbr, 48, 1)                  # FSInfo = 1
    struct.pack_into("<H", vbr, 50, 6)                  # BkBootSec = 6
    vbr[64] = 0x80                                      # DrvNum
    vbr[66] = 0x29                                      # BootSig
    struct.pack_into("<I", vbr, 67, 0x43504144)         # VolID
    vbr[71:82] = b"CARDPUTERSD"                         # VolLab
    vbr[82:90] = b"FAT32   "                            # FilSysType
    vbr[510:512] = b"\x55\xaa"
    img[vbr_off : vbr_off + SECTOR_SIZE] = vbr
    # Backup boot sector at relative sector 6
    img[(part_start + 6) * SECTOR_SIZE : (part_start + 7) * SECTOR_SIZE] = vbr

    # 3. FSInfo at relative sector 1 (and backup at 7)
    fsinfo = bytearray(SECTOR_SIZE)
    struct.pack_into("<I", fsinfo, 0, 0x41615252)
    struct.pack_into("<I", fsinfo, 484, 0x61417272)
    # Updated after seeding files
    fsinfo[510:512] = b"\x55\xaa"

    fat_entries: dict[int, int] = {
        0: 0x0FFFFFF8,
        1: 0x0FFFFFFF,
    }
    next_cluster = 2

    def alloc_chain(payload: bytes) -> int:
        nonlocal next_cluster
        if not payload:
            payload = b"\x00"
        n_clus = max(1, (len(payload) + cluster_bytes - 1) // cluster_bytes)
        if next_cluster + n_clus - 2 > total_clusters:
            raise ValueError("Seed directory contents exceed FAT32 SD image capacity")
        first = next_cluster
        for i in range(n_clus):
            c = first + i
            fat_entries[c] = (c + 1) if (i + 1 < n_clus) else 0x0FFFFFFF
            chunk = payload[i * cluster_bytes : (i + 1) * cluster_bytes]
            c_off = (part_start + data_start_rel + (c - 2) * spc) * SECTOR_SIZE
            img[c_off : c_off + len(chunk)] = chunk
        next_cluster += n_clus
        return first

    def write_cluster_chain(first: int, payload: bytes) -> None:
        nonlocal next_cluster
        # Used for directories whose cluster number must be reserved ahead of "." / ".." entries
        n_clus = max(1, (len(payload) + cluster_bytes - 1) // cluster_bytes)
        chain = [first]
        for _ in range(1, n_clus):
            chain.append(next_cluster)
            next_cluster += 1
        for idx, c in enumerate(chain):
            fat_entries[c] = chain[idx + 1] if (idx + 1 < len(chain)) else 0x0FFFFFFF
            chunk = payload[idx * cluster_bytes : (idx + 1) * cluster_bytes]
            c_off = (part_start + data_start_rel + (c - 2) * spc) * SECTOR_SIZE
            img[c_off : c_off + len(chunk)] = chunk

    def populate_dir(host_dir: Path | None, self_cluster: int, parent_cluster: int | None) -> None:
        dir_buf = bytearray()
        used_83: set[bytes] = set()
        if parent_cluster is not None:
            dir_buf += _sfn_entry(b".          ", 0x10, self_cluster, 0)
            p_clus = 0 if parent_cluster == 2 else parent_cluster
            dir_buf += _sfn_entry(b"..         ", 0x10, p_clus, 0)

        if host_dir is not None and host_dir.exists():
            for child in sorted(host_dir.iterdir(), key=lambda p: p.name):
                short11 = _short_83_name(child.name, used_83)
                for lfn in _encode_lfn_entries(child.name, short11):
                    dir_buf += lfn
                if child.is_dir():
                    nonlocal next_cluster
                    child_clus = next_cluster
                    next_cluster += 1
                    dir_buf += _sfn_entry(short11, 0x10, child_clus, 0)
                    populate_dir(child, child_clus, self_cluster)
                elif child.is_file():
                    raw = child.read_bytes()
                    first_c = alloc_chain(raw) if len(raw) > 0 else 0
                    dir_buf += _sfn_entry(short11, 0x20, first_c, len(raw))

        if len(dir_buf) == 0:
            dir_buf += bytes(32)
        write_cluster_chain(self_cluster, bytes(dir_buf))

    # Reserve cluster 2 for root directory
    root_cluster = next_cluster
    next_cluster += 1
    populate_dir(Path(seed_dir) if seed_dir is not None else None, root_cluster, None)

    free_clusters = max(0, total_clusters - (next_cluster - 2))
    struct.pack_into("<I", fsinfo, 488, free_clusters)
    struct.pack_into("<I", fsinfo, 492, next_cluster)
    img[(part_start + 1) * SECTOR_SIZE : (part_start + 2) * SECTOR_SIZE] = fsinfo
    img[(part_start + 7) * SECTOR_SIZE : (part_start + 8) * SECTOR_SIZE] = fsinfo

    # Write FAT1 and FAT2
    fat1_off = (part_start + reserved_sectors) * SECTOR_SIZE
    fat2_off = (part_start + reserved_sectors + fat_sectors) * SECTOR_SIZE
    for c_idx, val in fat_entries.items():
        struct.pack_into("<I", img, fat1_off + c_idx * 4, val & 0x0FFFFFFF)
        struct.pack_into("<I", img, fat2_off + c_idx * 4, val & 0x0FFFFFFF)

    out.write_bytes(img)
    return out
