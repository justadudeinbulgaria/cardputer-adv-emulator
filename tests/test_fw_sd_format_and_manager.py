"""Tests for 32+ GB SDXC FAT32 formatting, unformatted/exFAT boot dialog, and SD Manager UI + CLI."""

from __future__ import annotations

import struct
import time
from pathlib import Path

import pytest

from conftest import boot_to_main_menu, start_cardputer, step_to_menu_item

SECTOR_SIZE = 512
SDXC_64GB_SECTORS = (64 * 1024 * 1024 * 1024) // SECTOR_SIZE   # 134,217,728 sectors (64.0 GiB)
SDXC_128GB_SECTORS = (128 * 1024 * 1024 * 1024) // SECTOR_SIZE # 268,435,456 sectors (128.0 GiB)


def _build_exfat_and_gpt_header_sectors() -> tuple[bytes, bytes]:
    """Build an LBA 0 exFAT VBR ('EXFAT   ') and a stale LBA 1 GPT header ('EFI PART')."""
    lba0 = bytearray(SECTOR_SIZE)
    lba0[0:3] = b"\xeb\x76\x90"
    lba0[3:11] = b"EXFAT   "
    lba0[510:512] = b"\x55\xaa"

    lba1 = bytearray(SECTOR_SIZE)
    lba1[0:8] = b"EFI PART"
    struct.pack_into("<I", lba1, 8, 0x00010000)
    struct.pack_into("<I", lba1, 12, 92)
    return bytes(lba0), bytes(lba1)


def _build_gpt_protective_mbr_and_header(total_sectors: int) -> tuple[bytes, bytes]:
    """Build a protective GPT MBR (type 0xEE) at LBA 0 and 'EFI PART' at LBA 1."""
    lba0 = bytearray(SECTOR_SIZE)
    capped = min(0xFFFFFFFF, total_sectors - 1)
    struct.pack_into("<BBBBBBBBII", lba0, 446, 0x00, 0x00, 0x02, 0x00, 0xEE, 0xFF, 0xFF, 0xFF, 1, capped)
    lba0[510:512] = b"\x55\xaa"

    lba1 = bytearray(SECTOR_SIZE)
    lba1[0:8] = b"EFI PART"
    return bytes(lba0), bytes(lba1)


def _seed_unformatted_sdxc(tmp_path: Path, backend: str, total_sectors: int, mode: str = "exfat") -> Path:
    if mode == "exfat":
        lba0, lba1 = _build_exfat_and_gpt_header_sectors()
    else:
        lba0, lba1 = _build_gpt_protective_mbr_and_header(total_sectors)

    if backend == "qemu":
        img_path = tmp_path / f"sdxc_{total_sectors}_{mode}.img"
        with img_path.open("wb") as f:
            f.truncate(total_sectors * SECTOR_SIZE)
            f.seek(0)
            f.write(lba0)
            f.write(lba1)
        return img_path

    sd_dir = tmp_path / f"native_sdxc_{total_sectors}_{mode}"
    sd_dir.mkdir(parents=True, exist_ok=True)
    (sd_dir / ".raw_sd_sectors").write_text(str(total_sectors), encoding="utf-8")
    raw_bin = sd_dir / ".raw_sd_card.bin"
    with raw_bin.open("wb") as f:
        # Sparse 16 MB window is enough on native to capture MBR + LBA 8192 BPB/FSInfo/FAT start,
        # while total_sectors drives full 64 GB / 128 GB layout and streaming FAT write counts.
        f.truncate(16 * 1024 * 1024)
        f.seek(0)
        f.write(lba0)
        f.write(lba1)
    return sd_dir


def _send_cli_and_wait(emu, cmd: str, expect: str, timeout_s: float = 10.0) -> str:
    emu.serial_send(cmd + "\n")
    deadline = time.monotonic() + timeout_s
    last = ""
    while time.monotonic() < deadline:
        last = emu.serial_tail(220)
        if expect in last:
            return last
        time.sleep(0.15)
    raise AssertionError(f"Timed out waiting for {expect!r} after CLI {cmd!r}; serial_tail=\n{last[-800:]}")


@pytest.mark.parametrize("backend", ["native", "qemu"])
def test_unformatted_64gb_sdxc_exfat_boot_dialog_skip_and_sd_manager_format(tmp_path, backend):
    """Verify:
    1. Booting with a 64 GB factory-exFAT SDXC card detects the physical card ('SDXC', '64.0 GB', 'exFAT')
       and shows the Unformatted SD dialog instead of 'No SD card detected'.
    2. Pressing Enter immediately selects the safe default ('Skip'), leaving the raw card untouched.
    3. Files menu exposes 'SD Manager' even while SD is unformatted.
    4. Formatting from SD Manager writes a spec-compliant 4 MB-aligned (LBA 8192), 32 KB-cluster (SecPerClus=64)
       FAT32 volume, wipes stale LBA 1 GPT headers, mounts cleanly via FatFs, and initializes /bruce/."""
    sd_arg = _seed_unformatted_sdxc(tmp_path, backend, SDXC_64GB_SECTORS, mode="exfat")

    with start_cardputer(tmp_path / f"sdxc64_{backend}", backend, sd_path=sd_arg) as emu:
        emu.wait_text("Press ANY KEY", timeout_ms=30000 if backend == "qemu" else 10000)
        emu.key("enter")

        # Must show Unformatted SD prompt with SDXC + 64.0 GB + exFAT
        emu.wait_text("Unformatted SD", timeout_ms=25000 if backend == "qemu" else 10000)
        emu.wait_text("Format as FAT32?", timeout_ms=6000)
        vis_dlg = " ".join(emu.screen_json().get("visible_text", []))
        assert "SDXC" in vis_dlg, f"Expected SDXC card type in boot dialog, got: {vis_dlg}"
        assert "64.0 GB" in vis_dlg, f"Expected 64.0 GB capacity in boot dialog, got: {vis_dlg}"
        assert "exFAT" in vis_dlg, f"Expected exFAT signature in boot dialog, got: {vis_dlg}"

        # Default button MUST be Skip so a blind Enter tap never wipes a card
        emu.key("enter")
        boot_to_main_menu(emu, backend=backend, expect_warning=False, expect_new_sd=False)

        if backend == "qemu":
            with Path(sd_arg).open("rb") as f:
                assert f.read(16)[3:11] == b"EXFAT   ", "Skip button modified LBA 0 of unformatted SDXC card!"

        # Open Files -> SD Manager must be accessible even when SD is unmounted/unformatted
        step_to_menu_item(emu, "Files", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("SD Manager", timeout_ms=6000)
        step_to_menu_item(emu, "SD Manager", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("Card Info", timeout_ms=6000)

        # 1. Inspect Card Info while unformatted
        step_to_menu_item(emu, "Card Info", backend=backend)
        emu.key("enter")
        emu.wait_text("Unformatted", timeout_ms=6000)
        emu.wait_text("ESC / Enter: Back", timeout_ms=6000)
        info_vis = " ".join(emu.screen_json().get("visible_text", []))
        assert "SDXC" in info_vis and "64.0 GB" in info_vis and "exFAT" in info_vis, (
            f"Unexpected unformatted Card Info screen: {info_vis}"
        )
        emu.key("esc")
        emu.wait_text("Format SD", timeout_ms=6000)

        # 2. Format SD (FAT32) -> move from default Cancel to Format and confirm
        step_to_menu_item(emu, "Format SD", backend=backend)
        emu.key("enter")
        emu.wait_text("ERASE", timeout_ms=6000, case_sensitive=False)
        emu.key("/")  # Move selection from default [Cancel] to [Format]
        time.sleep(0.25 if backend == "native" else 0.45)
        emu.key("enter")

        # Wait for FAT32 format + mount + /bruce/ setup to complete
        emu.wait_text("FAT32 Ready", timeout_ms=45000 if backend == "qemu" else 15000)
        time.sleep(0.35 if backend == "native" else 0.6)
        emu.key("enter")
        emu.wait_text("Card Info", timeout_ms=6000)

        # 3. Re-open Card Info -> now Mounted FAT32 with 64.0 GB & 32 KB clusters!
        step_to_menu_item(emu, "Card Info", backend=backend)
        emu.key("enter")
        emu.wait_text("Mounted", timeout_ms=6000)
        emu.wait_text("ESC / Enter: Back", timeout_ms=6000)
        mounted_vis = " ".join(emu.screen_json().get("visible_text", []))
        assert "64.0 GB" in mounted_vis and "32 KB" in mounted_vis, (
            f"Expected Mounted 64.0 GB (32 KB clusters) in Card Info, got: {mounted_vis}"
        )
        emu.key("esc")
        time.sleep(0.3 if backend == "native" else 0.5)

        # Also verify via serial CLI `sd info` and `ls /bruce`
        cli_info = _send_cli_and_wait(emu, "sd info", "Mounted", timeout_s=10.0)
        assert "SDXC" in cli_info and "64.0 GB" in cli_info
        cli_ls = _send_cli_and_wait(emu, "ls /bruce", "README.txt", timeout_s=10.0)
        assert "captures" in cli_ls and "tools" in cli_ls

    # Verify raw MBR + wiped GPT + 4 MB-aligned FAT32 BPB + FSInfo on disk
    raw_file = Path(sd_arg) if backend == "qemu" else (Path(sd_arg) / ".raw_sd_card.bin")
    with raw_file.open("rb") as f:
        mbr = f.read(SECTOR_SIZE)
        lba1_after = f.read(SECTOR_SIZE)
        assert mbr[510:512] == b"\x55\xaa"
        part_type = mbr[446 + 4]
        part_start, part_sectors = struct.unpack_from("<II", mbr, 446 + 8)
        assert part_type == 0x0C, f"Expected MBR partition type 0x0C (FAT32 LBA), got 0x{part_type:02X}"
        assert part_start == 8192, f"Expected 4 MB SDXC alignment (LBA 8192), got {part_start}"
        assert part_sectors == SDXC_64GB_SECTORS - 8192
        assert lba1_after == bytes(SECTOR_SIZE), "Stale GPT header at LBA 1 was not wiped during FAT32 format!"

        f.seek(part_start * SECTOR_SIZE)
        vbr = f.read(SECTOR_SIZE)
        fsinfo = f.read(SECTOR_SIZE)
        assert vbr[510:512] == b"\x55\xaa"
        assert vbr[82:90] == b"FAT32   "
        assert vbr[13] == 64, f"Expected 64 sectors/cluster (32 KB) for 64 GB SDXC, got {vbr[13]}"
        assert struct.unpack_from("<I", fsinfo, 0)[0] == 0x41615252
        assert struct.unpack_from("<I", fsinfo, 484)[0] == 0x61417272
        free_clst = struct.unpack_from("<I", fsinfo, 488)[0]
        assert 0 < free_clst < 0xFFFFFFFF, f"Expected precomputed FSInfo free_clst, got 0x{free_clst:08X}"


@pytest.mark.parametrize("backend", ["native"])
def test_boot_format_dialog_accept_formats_128gb_gpt_sdxc_at_boot(tmp_path, backend):
    """Booting with a 128 GB GPT-partitioned SDXC card and choosing [Format] right in the boot dialog
    formats it with 32 KB clusters, initializes /bruce/, and boots into Main Menu with SD mounted."""
    sd_dir = _seed_unformatted_sdxc(tmp_path, backend, SDXC_128GB_SECTORS, mode="gpt")

    with start_cardputer(tmp_path / "sdxc128_boot", backend, sd_path=sd_dir) as emu:
        emu.wait_text("Press ANY KEY", timeout_ms=10000)
        emu.key("enter")

        emu.wait_text("Unformatted SD", timeout_ms=10000)
        emu.wait_text("Format as FAT32?", timeout_ms=6000)
        vis = " ".join(emu.screen_json().get("visible_text", []))
        assert "128.0 GB" in vis and "GPT" in vis, f"Expected 128.0 GB GPT in boot dialog, got: {vis}"

        # Select [Format] in boot dialog -> confirm in safety prompt
        emu.key("/")
        time.sleep(0.25)
        emu.key("enter")
        emu.wait_text("ERASE", timeout_ms=6000, case_sensitive=False)
        emu.key("/")
        time.sleep(0.25)
        emu.key("enter")

        emu.wait_text("FAT32 Ready", timeout_ms=15000)
        time.sleep(0.3)
        emu.key("enter")

        boot_to_main_menu(emu, backend=backend, expect_warning=False, expect_new_sd=False)
        assert (sd_dir / "bruce" / ".bruce_initialized").exists()
        assert (sd_dir / "bruce" / "README.txt").exists()
        cli_info = _send_cli_and_wait(emu, "sd info", "128.0 GB", timeout_s=8.0)
        assert "Mounted" in cli_info and "SDXC" in cli_info


@pytest.mark.parametrize("backend", ["native", "qemu"])
def test_sd_manager_benchmark_clean_junk_repair_and_eject_remount(tmp_path, backend):
    """Verify SD Manager tools via both UI and `sd` serial CLI:
    - Clean Temp & Junk deletes macOS `._*`, `.DS_Store`, and `*.tmp` without touching user files.
    - Init / Repair `/bruce/` restores deleted `/bruce/*` subdirectories non-destructively.
    - Speed Benchmark verifies 4 KB streaming write/read throughput and removes `.bench.tmp`.
    - Safe Eject (`sd eject`) and Remount (`sd mount`) toggle mount state cleanly."""
    seed = tmp_path / f"mgr_seed_{backend}"
    (seed / "bruce" / "notes").mkdir(parents=True, exist_ok=True)
    (seed / "bruce" / "captures").mkdir(parents=True, exist_ok=True)
    (seed / "bruce" / "notes" / "keep.txt").write_text("important note", encoding="utf-8")
    (seed / "bruce" / "notes" / "._keep.txt").write_bytes(b"\x00\x05\x16\x07macos")
    (seed / ".DS_Store").write_bytes(b"\x00\x00\x00\x01Bud1")
    (seed / "bruce" / "captures" / " orphan.pcap.tmp".strip()).write_bytes(b"partial")

    sd_arg = seed if backend == "native" else None
    if backend == "qemu":
        from cardputer_emu.flash import build_fat32_sd_image

        sd_arg = build_fat32_sd_image(tmp_path / "mgr_qemu.img", size_mb=64, seed_dir=seed)

    with start_cardputer(tmp_path / f"mgr_{backend}", backend, sd_path=sd_arg) as emu:
        boot_to_main_menu(emu, backend=backend)

        # 1. Clean Temp & Junk via serial CLI `sd clean`
        clean_out = _send_cli_and_wait(emu, "sd clean", "SD CLEAN OK:", timeout_s=12.0)
        assert "removed=3" in clean_out, f"Expected 3 junk/tmp files removed, got: {clean_out}"
        notes_ls = _send_cli_and_wait(emu, "ls /bruce/notes", "keep.txt", timeout_s=8.0)
        assert "._keep.txt" not in notes_ls

        # 2. Delete /bruce/wordlists and repair via `sd init`
        emu.serial_send("rmdir /bruce/wordlists\n")
        time.sleep(0.4 if backend == "native" else 0.8)
        _send_cli_and_wait(emu, "sd init", "SD INIT OK", timeout_s=10.0)
        bruce_ls = _send_cli_and_wait(emu, "ls /bruce", "wordlists", timeout_s=8.0)
        assert "wordlists" in bruce_ls

        # 3. Speed Benchmark via `sd bench`
        bench_out = _send_cli_and_wait(emu, "sd bench", "SD BENCH OK:", timeout_s=20.0)
        assert "KB/s" in bench_out

        # 4. Safe Eject + Remount via `sd eject` / `sd mount`
        _send_cli_and_wait(emu, "sd eject", "SD EJECTED", timeout_s=8.0)
        unmounted_info = _send_cli_and_wait(emu, "sd info", "Unmounted", timeout_s=8.0)
        assert "Unmounted" in unmounted_info
        _send_cli_and_wait(emu, "sd mount", "SD MOUNTED", timeout_s=10.0)

        # 5. Also verify `Files -> SD Manager -> Speed Benchmark` UI renders and exits cleanly
        step_to_menu_item(emu, "Files", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("SD Manager", timeout_ms=6000)
        step_to_menu_item(emu, "SD Manager", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("Card Info", timeout_ms=6000)
        step_to_menu_item(emu, "Speed Benchmark", backend=backend)
        emu.key("enter")
        emu.wait_text("KB/s", timeout_ms=20000 if backend == "qemu" else 10000)
        emu.key("esc")
        emu.wait_text("Card Info", timeout_ms=6000)
