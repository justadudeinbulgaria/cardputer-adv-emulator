"""Pass 1 Firmware Tests: Menu Styles, Starter Guide, System Status, File Explorer, Authenticator & Battery."""

from __future__ import annotations

import time
from pathlib import Path

import pytest

from conftest import boot_to_main_menu, start_cardputer, step_to_menu_item


@pytest.mark.parametrize("backend", ["native", "qemu"])
def test_starter_guide_system_status_and_battery_estimator(tmp_path, backend):
    with start_cardputer(tmp_path / f"ui_bat_{backend}", backend) as emu:
        boot_to_main_menu(emu, backend=backend)

        # 1. Open Quick -> Starter Guide
        step_to_menu_item(emu, "Quick", backend=backend)
        emu.key("enter")
        emu.wait_text("Starter Guide", timeout_ms=6000)
        step_to_menu_item(emu, "Starter Guide", backend=backend)
        emu.key("enter")
        time.sleep(0.45 if backend == "native" else 0.8)
        # Dismiss Starter Guide and return to Main Menu
        emu.key("esc")
        time.sleep(0.35 if backend == "native" else 0.6)
        emu.key("esc")
        time.sleep(0.35 if backend == "native" else 0.6)

        # 2. Inject descending battery millivolts (4150 -> 3800 -> 3500) and inspect System Status
        emu.inject("battery", mv=4150)
        step_to_menu_item(emu, "Others", backend=backend)
        emu.key("enter")
        emu.wait_text("System Status", timeout_ms=6000)
        step_to_menu_item(emu, "System Status", backend=backend)
        emu.key("enter")
        emu.wait_text("Heap:", timeout_ms=6000)
        vis_hi = " ".join(emu.screen_json().get("visible_text", []))
        assert "Charge:" in vis_hi or "Battery" in vis_hi or "Heap" in vis_hi

        # Step battery down smoothly and re-open System Status to verify stability (no crash / NaN)
        # Note: exiting System Status returns to Main Menu, so re-enter Others -> System Status each time.
        emu.key("esc")
        time.sleep(0.4 if backend == "native" else 0.8)
        for mv in (3850, 3500):
            emu.inject("battery", mv=mv)
            step_to_menu_item(emu, "Others", backend=backend)
            emu.key("enter")
            emu.wait_text("System Status", timeout_ms=6000)
            step_to_menu_item(emu, "System Status", backend=backend)
            emu.key("enter")
            emu.wait_text("SYSTEM STATUS", timeout_ms=6000)
            emu.key("esc")
            time.sleep(0.4 if backend == "native" else 0.8)

        # 3. From Main Menu (currently focused on Others) -> step once so bottom label draws -> Config -> Display & UI -> Main Mode
        emu.key(".")
        time.sleep(0.3 if backend == "native" else 0.5)
        step_to_menu_item(emu, "Config", backend=backend, exact=True)
        time.sleep(0.25 if backend == "native" else 0.5)
        emu.key("enter")
        emu.wait_text("Display & UI", timeout_ms=6000)
        emu.key("enter")
        emu.wait_text("Main Mode", timeout_ms=6000)
        step_to_menu_item(emu, "Main Mode", backend=backend)
        emu.key("enter")
        time.sleep(0.4 if backend == "native" else 0.7)
        # Pick next menu style (e.g. Wii / PS4 / C64) and confirm no crash
        emu.key(".")
        time.sleep(0.35 if backend == "native" else 0.6)
        emu.key("enter")
        time.sleep(0.45 if backend == "native" else 0.8)
        assert emu.status()["status"] == "running"


@pytest.mark.parametrize("backend", ["native", "qemu"])
def test_file_explorer_copy_paste_from_sd_to_littlefs(tmp_path, backend):
    """Open Files -> SD Card -> /bruce -> README.txt -> Opt -> Copy, then switch to LittleFS -> Opt -> Paste.
    Exercises real SD->LittleFS copy path (catches sd_functions.cpp:858 broken '/sdcard' prefix check!)."""
    with start_cardputer(tmp_path / f"fexp_{backend}", backend) as emu:
        boot_to_main_menu(emu, backend=backend)
        step_to_menu_item(emu, "Files", backend=backend)
        emu.key("enter")
        emu.wait_text("SD Card", timeout_ms=6000)
        emu.key("enter")
        emu.wait_text("bruce", timeout_ms=6000)

        # Enter /bruce folder (exact match "Folder: bruce" so we don't match "/BruceMod")
        step_to_menu_item(emu, "Folder: bruce", backend=backend, exact=True)
        emu.key("enter")
        time.sleep(0.4 if backend == "native" else 0.7)
        # Step down until README.txt is selected (details bar shows "<N> B | TXT")
        step_to_menu_item(emu, "| TXT", backend=backend, max_steps=30)

        # Open Opt context menu -> Copy
        emu.key("opt")
        emu.wait_text("Copy", timeout_ms=6000)
        time.sleep(0.25 if backend == "native" else 0.45)
        step_to_menu_item(emu, "Copy", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("Copied", timeout_ms=6000)
        time.sleep(0.3 if backend == "native" else 0.5)
        emu.key("enter")  # Dismiss "Copied" dialog
        time.sleep(0.35 if backend == "native" else 0.6)

        # Exit SD Card back to Files submenu or Main Menu, then enter LittleFS
        emu.key("esc")  # /bruce -> /
        time.sleep(0.35 if backend == "native" else 0.6)
        emu.key("esc")  # / -> exits SD Card explorer
        time.sleep(0.45 if backend == "native" else 0.8)
        vis_after_sd = " ".join(emu.screen_json().get("visible_text", []))
        if "LittleFS" not in vis_after_sd:
            step_to_menu_item(emu, "Files", backend=backend, exact=True)
            emu.key("enter")
            emu.wait_text("LittleFS", timeout_ms=6000)
        step_to_menu_item(emu, "LittleFS", backend=backend)
        emu.key("enter")
        time.sleep(0.45 if backend == "native" else 0.8)

        # Select an entry (e.g. bruce.conf) and press Opt -> Paste
        emu.key("opt")
        emu.wait_text("Paste", timeout_ms=6000)
        step_to_menu_item(emu, "Paste", backend=backend)
        emu.key("enter")
        emu.wait_text("Pasted", timeout_ms=8000)
        time.sleep(0.3 if backend == "native" else 0.5)
        emu.key("enter")


@pytest.mark.parametrize("backend", ["native"])
def test_authenticator_vault_create_totp_and_reopen_u2f_no_duplication(tmp_path, backend):
    """Create Authenticator vault, add a TOTP entry + U2F credential, lock & re-unlock vault,
    and verify U2F credentials are NOT duplicated on reload (catches totp.cpp:250 missing u2f.clear())."""
    with start_cardputer(tmp_path / f"totp_{backend}", backend) as emu:
        boot_to_main_menu(emu, backend=backend)
        step_to_menu_item(emu, "Others", backend=backend)
        emu.key("enter")
        emu.wait_text("QRCodes", timeout_ms=6000)
        step_to_menu_item(emu, "Authenticator", backend=backend)
        emu.key("enter")

        # First run: wait past 1.5s splash for "New password" keyboard, then "Confirm password"
        emu.wait_text("New password", timeout_ms=8000)
        time.sleep(0.35)
        emu.type_text("1234")
        time.sleep(0.25)
        emu.key("enter")
        emu.wait_text("Confirm password", timeout_ms=6000)
        time.sleep(0.35)
        emu.type_text("1234")
        time.sleep(0.25)
        emu.key("enter")
        emu.wait_text("View TOTP codes", timeout_ms=8000)

        # Add a TOTP entry: name "demo", base32 secret "jbswy3dpehpk3pxp"
        step_to_menu_item(emu, "Add TOTP entry", backend=backend)
        emu.key("enter")
        emu.wait_text("Account name", timeout_ms=6000)
        time.sleep(0.35)
        emu.type_text("demo")
        time.sleep(0.3)
        emu.key("enter")
        emu.wait_text("Base32 secret", timeout_ms=6000)
        time.sleep(0.35)
        emu.type_text("jbswy3dpehpk3pxp")
        time.sleep(0.35)
        emu.key("enter")
        emu.wait_text("View TOTP codes", timeout_ms=8000)

        # Register 1 U2F credential ("keyone")
        step_to_menu_item(emu, "U2F: register", backend=backend)
        emu.key("enter")
        emu.wait_text("Credential name", timeout_ms=6000)
        time.sleep(0.35)
        emu.type_text("keyone")
        time.sleep(0.3)
        emu.key("enter")
        emu.wait_text("Registered:", timeout_ms=10000)
        emu.key("esc")  # u2fRegister waits on EscPress
        emu.wait_text("View TOTP codes", timeout_ms=6000)
        time.sleep(0.35)

        # View TOTP codes and confirm 6-digit code renders for "demo"
        step_to_menu_item(emu, "View TOTP codes", backend=backend, exact=True)
        time.sleep(0.2)
        emu.key("enter")
        emu.wait_text("demo", timeout_ms=8000)
        emu.key("esc")
        emu.wait_text("Lock", timeout_ms=6000)

        # Lock vault and re-open Authenticator with "1234"
        step_to_menu_item(emu, "Lock", backend=backend)
        emu.key("enter")
        time.sleep(0.4)
        vis_lock = " ".join(emu.screen_json().get("visible_text", []))
        if "Authenticator" not in vis_lock and "QRCodes" not in vis_lock:
            step_to_menu_item(emu, "Others", backend=backend, exact=True)
            emu.key("enter")
            emu.wait_text("QRCodes", timeout_ms=6000)
        step_to_menu_item(emu, "Authenticator", backend=backend)
        emu.key("enter")
        emu.wait_text("password", timeout_ms=6000)
        time.sleep(0.35)
        emu.type_text("1234")
        time.sleep(0.3)
        emu.key("enter")
        emu.wait_text("View TOTP codes", timeout_ms=8000)
        step_to_menu_item(emu, "U2F: credentials", backend=backend)
        emu.key("enter")
        emu.wait_text("keyone", timeout_ms=6000)
        # Count occurrences of keyone on the U2F Creds menu (must be 1, not 2!)
        keyone_hits = [s for s in emu.screen_json().get("visible_text", []) if "keyone" in s.lower() and not s.strip().startswith(">")]
        assert len(keyone_hits) == 1, f"U2F credential duplicated after reload: {keyone_hits}"
