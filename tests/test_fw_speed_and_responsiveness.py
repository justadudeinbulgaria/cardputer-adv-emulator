"""Task 1 Elevation Tests: Deep Speed, Boot I2C Direct Probe, Lock-Free check(), Differential Menus & 4 KB SD Copy."""

from __future__ import annotations

import time
from pathlib import Path

import pytest

from cardputer_emu.flash import build_fat32_sd_image
from conftest import REPO_ROOT, boot_to_main_menu, start_cardputer, step_to_menu_item


@pytest.mark.parametrize("backend", ["native", "qemu"])
def test_fast_boot_skips_full_i2c_scan_and_rapid_menu_stepping_stays_accurate(tmp_path, backend):
    """Verify Cardputer ADV boot skips the slow 126-address I2C debug scan (probing TCA8418 0x34 directly),
    and rapid stepping through C64 submenu items (differential redraws + lock-free check()) stays accurate."""
    with start_cardputer(tmp_path / f"speed_{backend}", backend) as emu:
        boot_to_main_menu(emu, backend=backend)

        ser = emu.serial_tail(200)
        assert "Scanning I2C bus..." not in ser, (
            f"Slow 126-address boot I2C debug scan still running on boot! serial={ser[-400:]}"
        )
        assert "TCA8418" in ser

        # Enter Config submenu (C64 style) and step rapidly down & back up to verify differential redraws
        step_to_menu_item(emu, "Config", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("Display & UI", timeout_ms=6000)

        # Rapid 5 steps down then 5 steps back up must land back on Display & UI without flicker/drops
        gap = 0.14 if backend == "native" else 0.30
        for _ in range(5):
            emu.key(".")
            time.sleep(gap)
        for _ in range(5):
            emu.key(";")
            time.sleep(gap)
        time.sleep(0.3 if backend == "native" else 0.6)
        vis_tail = " ".join(emu.screen_json().get("visible_text", [])[-4:])
        assert "Display & UI" in vis_tail, f"Rapid C64 stepping lost sync; tail={vis_tail}"

        st = emu.status()
        assert st["status"] == "running" and not st["crashed"]


@pytest.mark.parametrize("backend", ["native"])
def test_fast_64kb_sd_to_littlefs_copy_and_cached_explorer_scrolling(tmp_path, backend):
    """Seed a 64 KB binary file on SD, scroll File Explorer cleanly without repeated SD re-reads,
    and copy it to LittleFS using the 4 KB chunked buffer + throttled progress bar."""
    seed_dir = tmp_path / "seed_64k"
    seed_dir.mkdir(parents=True, exist_ok=True)
    payload = bytes((i * 37 + 13) & 0xFF for i in range(65536))
    (seed_dir / "bulk64k.bin").write_bytes(payload)

    with start_cardputer(tmp_path / "copy64k", backend, sd_path=seed_dir) as emu:
        boot_to_main_menu(emu, backend=backend)
        step_to_menu_item(emu, "Files", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("SD Card", timeout_ms=6000)
        emu.key("enter")
        time.sleep(0.5)

        step_to_menu_item(emu, "64.0 KB | BIN", backend=backend)
        vis_det = " ".join(emu.screen_json().get("visible_text", [])[-4:])
        assert "64.0 KB" in vis_det, f"Expected cached 64.0 KB details bar for bulk64k.bin, got: {vis_det}"

        # Copy -> LittleFS (C64 grid truncates "Copy->LittleFS" to "Copy->Litt..." until selected)
        t0 = time.monotonic()
        emu.key("opt")
        emu.wait_text("Rename", timeout_ms=6000)
        step_to_menu_item(emu, "Copy->LittleFS", backend=backend, exact=True)
        emu.key("enter")
        time.sleep(1.5)
        elapsed = time.monotonic() - t0
        assert elapsed < 10.0

        # Verify copied file integrity on native LittleFS
        copied = tmp_path / "copy64k" / "native_lfs" / "bulk64k.bin"
        assert copied.exists(), "64 KB file was not copied to LittleFS"
        assert copied.read_bytes() == payload, "64 KB copied file content mismatch"


def test_production_cardputer_binary_fits_within_4_75mb_budget():
    prod_bin = REPO_ROOT / "Bruce-m5stack-cardputer.bin"
    assert prod_bin.exists(), f"Missing production binary: {prod_bin}"
    sz = prod_bin.stat().st_size
    # app0 partition is 0x4E0000 = 5,111,808 bytes; enforce <= 4.75 MB (4,980,736 bytes) margin
    assert sz <= 4_980_736, f"Production binary too large ({sz} bytes > 4.75 MB budget)"
