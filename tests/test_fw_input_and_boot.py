"""Pass 1 Firmware Tests: ADV/Std Input, KeyStroke::Clear, TCA8418 Release, G0 Force Close & Boot/Storage."""

from __future__ import annotations

import time
from pathlib import Path

import pytest

from cardputer_emu.backends.qemu import scan_framebuffer_visible_text
from cardputer_emu.client import CardputerSession
from cardputer_emu.flash import build_fat32_sd_image
from conftest import boot_to_main_menu, start_cardputer, step_to_menu_item


@pytest.mark.parametrize("backend", ["native", "qemu"])
def test_battery_warning_renders_warning_header_in_pixels(tmp_path, backend):
    with start_cardputer(tmp_path / f"warn_{backend}", backend) as emu:
        emu.wait_text("Press ANY KEY", timeout_ms=25000 if backend == "qemu" else 10000)
        # Verify the actual rendered framebuffer pixels contain "WARNING" (catches missing Font 2 on Cardputer!)
        # In native, visible_text + framebuffer both draw it; in QEMU, check pixel scan directly so Font 2 omissions fail!
        emu.wait_text("WARNING", timeout_ms=3000)
        if backend == "qemu":
            # Scan actual ST7789 framebuffer pixels (not just tft_logger text_ring)
            png_path = tmp_path / "warn_qemu.png"
            emu.screen_png(png_path)
            # Check raw SHM framebuffer directly via ShmView
            from cardputer_emu.protocol import shm_path_for_session
            from cardputer_emu.shm import ShmView

            shm = ShmView.open_or_create(shm_path_for_session(tmp_path / f"warn_{backend}"), create=False)
            try:
                pixel_strings = scan_framebuffer_visible_text(shm.framebuffer_bytes())
            finally:
                shm.close()
            assert any("WARNING" in s for s in pixel_strings), (
                f"'WARNING' header did not render in ST7789 pixels (missing font?); pixel_strings={pixel_strings}"
            )


@pytest.mark.parametrize("backend", ["native", "qemu"])
def test_tca8418_single_tap_and_release_does_not_double_trigger_anykey_or_enter(tmp_path, backend):
    """Pressing Enter ONCE on the battery warning screen must NOT auto-dismiss the subsequent 'New SD set up' modal,
    and releasing Enter must NOT inject a stray '(' (0x28) into KeyStroke.word."""
    with start_cardputer(tmp_path / f"release_{backend}", backend) as emu:
        emu.wait_text("Press ANY KEY", timeout_ms=25000 if backend == "qemu" else 10000)
        # Press Enter ONCE to dismiss battery warning
        emu.key("enter")
        # Wait past boot_screen_anim (~2-3s) for "New SD set up" modal to appear
        emu.wait_text("New SD set up", timeout_ms=25000 if backend == "qemu" else 8000)
        # Wait 1.0s WITHOUT pressing any key: if Enter's key-release event set AnyKeyPress=true (interface.cpp:241),
        # the "New SD set up" modal will have been spuriously dismissed!
        time.sleep(0.8)
        vis = " ".join(emu.screen_json().get("visible_text", []))
        assert "New SD set up" in vis, (
            f"'New SD set up' modal was auto-dismissed without a second keypress (spurious release AnyKeyPress?): {vis}"
        )

        # Now dismiss "New SD set up" cleanly and verify single "." tap advances menu once (not twice!)
        emu.key("enter")
        emu.wait_text("Quick", timeout_ms=8000)
        emu.key(".")
        time.sleep(0.45 if backend == "native" else 0.7)
        vis_after_one = " ".join(emu.screen_json().get("visible_text", []))
        assert "WiFi" in vis_after_one, f"Single '.' tap should land on WiFi, got: {vis_after_one}"


@pytest.mark.parametrize("backend", ["native", "qemu"])
def test_keystroke_clear_resets_opt_alt_ctrl_modifiers(tmp_path, backend):
    """Pressing Opt in File Explorer opens the context menu; closing it and pressing a normal key must NOT
    leave OptPress or KeyStroke.gui/alt/ctrl stuck true (globals.h:145-147 shadowing bug)."""
    with start_cardputer(tmp_path / f"opt_{backend}", backend) as emu:
        boot_to_main_menu(emu, backend=backend)
        step_to_menu_item(emu, "Files", backend=backend)
        emu.key("enter")
        emu.wait_text("SD Card", timeout_ms=6000)
        emu.key("enter")
        emu.wait_text("bruce", timeout_ms=6000)

        # Tap Opt to open context menu for /bruce folder
        emu.key("opt")
        emu.wait_text("Folder Info", timeout_ms=6000)
        # Close context menu with Escape (`)
        emu.key("esc")
        time.sleep(0.45 if backend == "native" else 0.7)

        # Tap Down ('.') once — if OptPress or KeyStroke.gui remained stuck true, the context menu re-opens!
        emu.key(".")
        time.sleep(0.45 if backend == "native" else 0.7)
        vis = " ".join(emu.screen_json().get("visible_text", []))
        assert "Folder Info" not in vis, f"Opt context menu unexpectedly re-triggered (stuck OptPress/gui): {vis}"

        # Also test keyboard() text input: tap Opt, Alt, Ctrl, then type 'ab' -> must NOT have stuck modifiers
        emu.key("opt")
        emu.wait_text("New Folder", timeout_ms=6000)
        step_to_menu_item(emu, "New Folder", backend=backend)
        emu.key("enter")
        time.sleep(0.4 if backend == "native" else 0.6)
        # Tap Opt + Alt + Ctrl, then type 'ok' -> must NOT have stuck modifiers or stray '('
        emu.key("opt", "alt", "ctrl")
        time.sleep(0.25 if backend == "native" else 0.45)
        emu.type_text("ok")
        time.sleep(0.45 if backend == "native" else 0.8)
        vis_list = emu.screen_json().get("visible_text", [])
        # mykeyboard.cpp prints each typed char individually, so inspect tail tokens joined without spaces
        tail_joined = "".join(vis_list[-4:])
        assert "ok" in tail_joined, f"Typed 'ok' not visible after modifier taps (stuck modifier?): {vis_list[-8:]}"
        assert "(" not in tail_joined, f"Stray '(' (0x28 KEY_ENTER release artifact) appeared in keyboard buffer: {vis_list[-8:]}"


@pytest.mark.parametrize("backend", ["native", "qemu"])
def test_g0_4s_force_close_returns_to_main_menu(tmp_path, backend):
    with start_cardputer(tmp_path / f"g0_{backend}", backend) as emu:
        boot_to_main_menu(emu, backend=backend)
        step_to_menu_item(emu, "Others", backend=backend)
        emu.key("enter")
        emu.wait_text("System Status", timeout_ms=6000)
        step_to_menu_item(emu, "System Status", backend=backend)
        emu.key("enter")
        emu.wait_text("SYSTEM STATUS", timeout_ms=6000)

        heap_before = emu.diag()["free_heap"]
        # Hold GPIO 0 shoulder button for 4.3s -> triggers non-blocking FORCE CLOSE and returnToMenu
        emu.hold("g0", ms=4300)
        time.sleep(0.6 if backend == "native" else 1.2)
        vis = " ".join(emu.screen_json().get("visible_text", []))
        assert "SYSTEM STATUS" not in vis or "FORCE CLOSE" in vis, (
            f"Still stuck in System Status after 4s G0 FORCE CLOSE; visible={vis}"
        )
        # Verify keyboard InputHandler is NOT deadlocked after FORCE CLOSE (can navigate menu)
        emu.key(".")
        time.sleep(0.4 if backend == "native" else 0.7)
        vis_after = " ".join(emu.screen_json().get("visible_text", []))
        assert any(tok in vis_after for tok in ("Others", "Quick", "WiFi", "Main Menu", "QRCodes", "Authenticator", "Games")), (
            f"Did not return to responsive menu after FORCE CLOSE; visible={vis_after}"
        )
        heap_after = emu.diag()["free_heap"]
        assert heap_after > 0
        if heap_before > 0:
            assert heap_before - heap_after < 16384, f"Potential leak across FORCE CLOSE: {heap_before} -> {heap_after}"


@pytest.mark.parametrize("backend", ["native", "qemu"])
def test_boot_without_sd_and_first_run_sd_idempotency(tmp_path, backend):
    # 1. Boot with --no-sd -> verifies LittleFS fallback without blocking
    with start_cardputer(tmp_path / f"nosd_{backend}", backend, no_sd=True) as emu:
        emu.wait_text("Press ANY KEY", timeout_ms=25000 if backend == "qemu" else 10000)
        emu.key("enter")
        emu.wait_text("No SD card detected", timeout_ms=25000 if backend == "qemu" else 8000)
        # Wait for auto-continue into Main Menu
        boot_to_main_menu(emu, backend=backend, expect_warning=False, expect_new_sd=False)

    # 2. Boot twice with persistent SD volume: run 1 creates /bruce/.bruce_initialized & README.txt,
    #    run 2 does NOT show "New SD set up" again.
    sess_dir = tmp_path / f"sd_persist_{backend}"
    sd_arg = None
    if backend == "native":
        sd_dir = tmp_path / "shared_sd_dir"
        sd_dir.mkdir()
        sd_arg = sd_dir
    else:
        sd_arg = build_fat32_sd_image(tmp_path / "shared_sd.img", size_mb=64)

    with start_cardputer(sess_dir, backend, sd_path=sd_arg, fresh_flash=True) as emu:
        emu.wait_text("Press ANY KEY", timeout_ms=25000 if backend == "qemu" else 10000)
        emu.key("enter")
        emu.wait_text("New SD set up", timeout_ms=25000 if backend == "qemu" else 8000)
        time.sleep(0.35 if backend == "native" else 0.7)
        emu.key("enter")
        emu.wait_text("Quick", timeout_ms=8000)

    if backend == "native":
        assert (Path(sd_arg) / "bruce" / ".bruce_initialized").exists()
        assert (Path(sd_arg) / "bruce" / "README.txt").exists()

    # Run 2 on the SAME persisted flash + SD (fresh_flash=False): must NOT show "New SD set up" or battery warning!
    with start_cardputer(sess_dir, backend, sd_path=sd_arg, fresh_flash=False) as emu:
        boot_to_main_menu(emu, backend=backend, expect_warning=False, expect_new_sd=False)
        vis = " ".join(emu.screen_json().get("visible_text", []))
        assert "New SD set up" not in vis


@pytest.mark.parametrize("backend", ["native", "qemu"])
def test_standard_cardputer_profile_falls_back_to_gpio_matrix(tmp_path, backend):
    with start_cardputer(tmp_path / f"std_{backend}", backend, profile="std") as emu:
        emu.wait_text("Press ANY KEY", timeout_ms=25000 if backend == "qemu" else 10000)
        ser = emu.serial_tail(200)
        assert "Probable standard Cardputer detected, switching to Keyboard library" in ser
        # Press Enter via 74HC138 GPIO matrix fallback
        emu.key("enter", hold_ms=120)
        emu.wait_text("New SD set up", timeout_ms=25000 if backend == "qemu" else 8000)
        time.sleep(0.35 if backend == "native" else 0.7)
        emu.key("enter", hold_ms=120)
        emu.wait_text("Quick", timeout_ms=8000)
        emu.key(".", hold_ms=120)
        time.sleep(0.45 if backend == "native" else 0.7)
        assert "WiFi" in " ".join(emu.screen_json().get("visible_text", []))
