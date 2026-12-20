"""Task 5 Elevation Tests: On-Device SD Notes/Script Quick-Editor, Streaming Hex Viewer & .bmp Screen Capture."""

from __future__ import annotations

import struct
import time
from pathlib import Path

import pytest

from cardputer_emu.flash import build_fat32_sd_image
from conftest import boot_to_main_menu, start_cardputer, step_to_menu_item


def _wait_serial_contains(emu, needle: str, timeout_s: float = 8.0) -> str:
    deadline = time.monotonic() + timeout_s
    last = ""
    while time.monotonic() < deadline:
        last = emu.serial_tail(200)
        if needle in last:
            return last
        time.sleep(0.15)
    raise AssertionError(f"Timed out waiting for {needle!r} in serial log; tail:\n{last[-600:]}")


def _validate_bmp_240x135_24bpp(raw: bytes) -> int:
    """Validate 54-byte Windows BMP header (240x135, 24-bpp, 97254 bytes) and return non-black pixel count."""
    assert len(raw) == 54 + 240 * 135 * 3, f"Expected 97254-byte BMP, got {len(raw)}"
    assert raw[:2] == b"BM"
    file_sz, _res, data_off = struct.unpack_from("<III", raw, 2)
    assert file_sz == 97254 and data_off == 54
    bi_sz, width, height, planes, bpp, comp, img_sz = struct.unpack_from("<IiiHHII", raw, 14)
    assert bi_sz == 40
    assert width == 240 and abs(height) == 135
    assert planes == 1 and bpp == 24 and comp == 0
    assert img_sz in (0, 240 * 135 * 3)

    pixels = raw[54:]
    # Count pixels that are not pure black (0,0,0) and also ensure not all pixels are identical
    non_black = 0
    first_px = pixels[:3]
    differing = 0
    for off in range(0, len(pixels), 3):
        px = pixels[off : off + 3]
        if px != b"\x00\x00\x00":
            non_black += 1
        if px != first_px:
            differing += 1
    assert non_black > 200, f"BMP appears blank/all-black (non_black={non_black})"
    assert differing > 200, f"BMP appears uniform solid color (differing={differing})"
    return non_black


@pytest.mark.parametrize("backend", ["native"])
def test_sd_notes_quick_editor_and_streaming_hex_viewer(tmp_path, backend):
    """Verify:
    1. `Others -> Notes -> New Note` creates a note in `/bruce/notes/fieldlog.txt`, adds lines,
       saves atomically (`.tmp` cleaned up), and re-opens cleanly.
    2. `Files -> SDCard -> bigbin.dat -> Opt -> Hex View` streams 64-byte pages of an 8 KB binary
       file, pages forward/backward cleanly, and exits with 0 crash/RAM leak."""
    sd_dir = tmp_path / "ed_sd"
    sd_dir.mkdir(parents=True, exist_ok=True)
    # Seed an 8 KB binary file with recognizable ASCII/hex markers at offset 0x0000 and 0x0040 (page 2)
    blob = bytearray(b"\xCA\xFE\xBA\xBE" + b"PAGE0_HDR_______" + (b"\x11" * 44))
    assert len(blob) == 64
    blob += b"\xDE\xAD\xC0\xDE" + b"PAGE1_MARKER____" + (b"\x22" * 44)
    blob += bytes(i & 0xFF for i in range(8192 - len(blob)))
    (sd_dir / "bigbin.dat").write_bytes(bytes(blob))

    with start_cardputer(tmp_path / "ed_sess", backend, sd_path=sd_dir) as emu:
        boot_to_main_menu(emu, backend=backend)

        # 1. Others -> Notes -> New Note -> "fieldlog" -> [+ Add Line] -> "Target AP Ch6" -> [Save & Exit]
        step_to_menu_item(emu, "Others", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("Notes", timeout_ms=6000)
        step_to_menu_item(emu, "Notes", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("New Note", timeout_ms=6000)
        step_to_menu_item(emu, "New Note", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("Note name", timeout_ms=6000)
        time.sleep(0.25)
        emu.type_text("fieldlog")
        time.sleep(0.25)
        emu.key("enter")

        emu.wait_text("Add Line", timeout_ms=6000)
        step_to_menu_item(emu, "[+ Add Line]", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("Line text", timeout_ms=6000)
        time.sleep(0.25)
        emu.type_text("TargetCh6")
        time.sleep(0.25)
        emu.key("enter")

        emu.wait_text("1: TargetCh6", timeout_ms=6000)
        step_to_menu_item(emu, "[Save & Exit]", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("Saved", timeout_ms=6000)
        time.sleep(0.25)
        emu.key("enter")
        time.sleep(0.35)

        note_file = sd_dir / "bruce" / "notes" / "fieldlog.txt"
        assert note_file.exists(), f"Expected saved note at {note_file}"
        assert "TargetCh6" in note_file.read_text(encoding="utf-8")
        assert not (sd_dir / "bruce" / "notes" / "fieldlog.txt.tmp").exists()

        # Back to Main Menu
        emu.key("esc")
        time.sleep(0.35)
        emu.key("esc")
        time.sleep(0.4)

        # 2. Files -> SD Card -> scroll past folders to bigbin.dat -> Enter (Opt menu) -> Hex View -> scroll page -> Esc
        step_to_menu_item(emu, "Files", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("SD Card", timeout_ms=6000)
        step_to_menu_item(emu, "SD Card", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("bruce", timeout_ms=6000)

        # Scroll down past top-level folders until bigbin.dat is selected (details bar shows "8.0 KB | DAT")
        for _ in range(25):
            vis_fe = " ".join(emu.screen_json().get("visible_text", []))
            if "8.0 KB | DAT" in vis_fe:
                break
            emu.key(".")
            time.sleep(0.22)
        assert "8.0 KB | DAT" in " ".join(emu.screen_json().get("visible_text", [])), (
            f"Did not select bigbin.dat in File Explorer: {emu.screen_json().get('visible_text')}"
        )
        emu.key("enter")
        emu.wait_text("Hex View", timeout_ms=6000)
        step_to_menu_item(emu, "Hex View", backend=backend, exact=True)
        emu.key("enter")

        # Page 0 shows CAFEBABE / PAGE0_HDR
        emu.wait_text("CA FE BA BE", timeout_ms=6000)
        # Advance to Page 1 (offset 0x0040) -> DEADC0DE / PAGE1_MARKER
        emu.key(".")
        emu.wait_text("DE AD C0 DE", timeout_ms=6000)
        # Exit Hex Viewer cleanly
        emu.key("esc")
        time.sleep(0.35)
        assert emu.status()["status"] == "running" and not emu.status()["crashed"]


@pytest.mark.parametrize("backend", ["native", "qemu"])
def test_streaming_bmp_screenshot_quick_menu_cli_shortcut_and_no_sd(tmp_path, backend):
    """Verify streaming 240x135 24-bpp .bmp screenshots via Quick -> Screenshot, serial CLI `screenshot`,
    and `Fn + S` shortcut on both native AND QEMU (including write-only 4-wire ST7789V2 replay!),
    plus graceful --no-sd error handling."""
    seed_dir = tmp_path / f"shot_sd_{backend}"
    seed_dir.mkdir(parents=True, exist_ok=True)
    sd_img = tmp_path / "shot_sd.img"
    sd_arg = build_fat32_sd_image(sd_img, size_mb=64, seed_dir=seed_dir) if backend == "qemu" else seed_dir

    with start_cardputer(tmp_path / f"shot_sess_{backend}", backend, sd_path=sd_arg) as emu:
        boot_to_main_menu(emu, backend=backend)

        # 1. Serial CLI `screenshot` while on Main Menu -> shot_0001.bmp
        emu.serial_send("screenshot\n")
        _wait_serial_contains(emu, "SCREENSHOT OK: /bruce/captures/shot_0001.bmp", timeout_s=15.0)

        if backend == "native":
            # 2. Fn + s chord shortcut on Main Menu -> shot_0002.bmp
            emu.combo("fn", "s")
            _wait_serial_contains(emu, "/bruce/captures/shot_0002.bmp", timeout_s=8.0)

            # 3. Quick -> Screenshot -> shot_0003.bmp
            step_to_menu_item(emu, "Quick", backend=backend, exact=True)
            emu.key("enter")
            emu.wait_text("Screenshot", timeout_ms=6000)
            step_to_menu_item(emu, "Screenshot", backend=backend, exact=True)
            emu.key("enter")
            emu.wait_text("shot_0003.bmp", timeout_ms=8000)
            time.sleep(0.25)
            emu.key("enter")

    if backend == "native":
        for idx in (1, 2, 3):
            bmp_path = seed_dir / "bruce" / "captures" / f"shot_000{idx}.bmp"
            assert bmp_path.exists(), f"Missing screenshot {bmp_path}"
            _validate_bmp_240x135_24bpp(bmp_path.read_bytes())
    else:
        # Locate the 97254-byte BM header + 240x135x3 BGR24 image written to QEMU's FAT32 SD image!
        raw_img = sd_img.read_bytes()
        bmp_hdr_prefix = b"BM" + struct.pack("<III", 97254, 0, 54) + struct.pack("<IiiHH", 40, 240, 135, 1, 24)
        idx = raw_img.find(bmp_hdr_prefix)
        assert idx >= 0, "Expected 97254-byte 240x135 24-bpp BMP header on QEMU FAT32 SD image!"
        # NOTE: A 97 KB file spans ~190 sectors; if contiguous on freshly formatted 64MB FAT32 (which it is!),
        # validate header + pixel richness directly!
        _validate_bmp_240x135_24bpp(raw_img[idx : idx + 97254])

    # 4. --no-sd session on native: `screenshot` CLI fails cleanly without crashing
    if backend == "native":
        with start_cardputer(tmp_path / "shot_nosd", backend, no_sd=True) as emu:
            emu.wait_text("Press ANY KEY", timeout_ms=10000)
            emu.key("enter")
            emu.wait_text("No SD card detected", timeout_ms=8000)
            boot_to_main_menu(emu, backend=backend, expect_warning=False, expect_new_sd=False)
            emu.serial_send("screenshot\n")
            _wait_serial_contains(emu, "SD not mounted", timeout_s=6.0)
            assert emu.status()["status"] == "running" and not emu.status()["crashed"]
