"""Pass 2 Firmware Tests: ADV GPS Info/Tracker, ES8311 Speaker/Mic Codec, and mQuickJS Interpreter Lifecycle."""

from __future__ import annotations

import time
from pathlib import Path

import pytest

from cardputer_emu.flash import build_fat32_sd_image
from conftest import boot_to_main_menu, start_cardputer, step_to_menu_item


@pytest.mark.parametrize("backend", ["native"])
def test_gps_info_and_tracker_nmea_parsing_and_clean_exit(tmp_path, backend):
    """Inject valid NMEA sentences on ADV GPS UART (pins 15/13 @ 115200), verify GPS Info parses
    fix/satellites and cycles views, and verify GPS Tracker exits cleanly on Esc (no WDT spin)."""
    with start_cardputer(tmp_path / f"gps_{backend}", backend) as emu:
        boot_to_main_menu(emu, backend=backend)

        # Feed valid GPGGA + GPRMC sentences into ADV GPS RX ring
        emu.inject("gps", nmea="$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*47")
        emu.inject("gps", nmea="$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*6A")

        step_to_menu_item(emu, "GPS", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("GPS Info", timeout_ms=6000)
        step_to_menu_item(emu, "GPS Info", backend=backend, exact=True)
        emu.key("enter")

        # Confirm GPS Info left "Waiting for GPS data" and displays parsed Fix + Sats on Screen 1,
        # then cycle to Screen 2 (Coordinates) and verify parsed latitude 48.117...
        emu.wait_text("Fix:  Yes", timeout_ms=6000)
        emu.key(".")
        emu.wait_text("48.117", timeout_ms=6000)
        emu.key("esc")
        time.sleep(0.45)

        # Enter GPS Tracker, verify responsive Esc exit inside the 5s wait loop
        emu.inject("gps", nmea="$GPGGA,123520,4807.040,N,01131.002,E,1,08,0.9,545.4,M,46.9,M,,*44")
        vis = " ".join(emu.screen_json().get("visible_text", []))
        if "GPS Tracker" not in vis:
            step_to_menu_item(emu, "GPS", backend=backend, exact=True)
            emu.key("enter")
            emu.wait_text("GPS Tracker", timeout_ms=6000)
        step_to_menu_item(emu, "GPS Tracker", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("GPS TRACKER", timeout_ms=6000)
        time.sleep(0.4)
        emu.key("esc")
        time.sleep(0.5)

        st = emu.status()
        assert st["status"] == "running" and not st["crashed"]


@pytest.mark.parametrize("backend", ["native", "qemu"])
def test_adv_es8311_audio_and_mquickjs_script_execution(tmp_path, backend):
    """Verify Cardputer ADV ES8311 (0x18) speaker/mic I2C transitions and mQuickJS script execution
    + clean teardown (`interpreter_state`, `interpreterTaskHandler`, and `serialcmdsTaskHandle` restart
    so a second script AND subsequent serial commands work without hang or crash)."""
    seed_dir = tmp_path / f"js_seed_{backend}"
    scripts_dir = seed_dir / "scripts"
    scripts_dir.mkdir(parents=True, exist_ok=True)
    (scripts_dir / "hello.js").write_text('console.log("HELLO_FROM_CARDPUTER_JS");\n', encoding="utf-8")

    if backend == "qemu":
        sd_arg: Path = build_fat32_sd_image(tmp_path / "js_sd.img", size_mb=64, seed_dir=seed_dir)
    else:
        sd_arg = seed_dir

    with start_cardputer(tmp_path / f"audio_js_{backend}", backend, sd_path=sd_arg) as emu:
        boot_to_main_menu(emu, backend=backend)

        # 1. Verify ES8311 (0x18) speaker was initialized during boot chime / tone command
        if backend == "native":
            emu.serial_send("tone 440 80\n")
            time.sleep(0.4)
            diag_audio = emu.diag()
            # ES8311 speaker powers up during tone and stays cleanly configured without crashing
            assert diag_audio["ok"] and not diag_audio["crashed"]
            assert diag_audio["tca8418_irq_low"] is False

            # Exercise Microphone Spectrum on Cardputer ADV -> ES8311 mic power-up & power-down on Esc
            step_to_menu_item(emu, "Others", backend=backend, exact=True)
            emu.key("enter")
            emu.wait_text("Microphone", timeout_ms=6000)
            step_to_menu_item(emu, "Microphone", backend=backend, exact=True)
            emu.key("enter")
            emu.wait_text("Spectrum", timeout_ms=6000)
            step_to_menu_item(emu, "Spectrum", backend=backend, exact=True)
            emu.key("enter")
            time.sleep(0.5)
            diag_mic_on = emu.diag()
            assert diag_mic_on["es8311_mic_on"] is True, (
                f"Expected ES8311 mic enabled while in Microphone Spectrum: {diag_mic_on}"
            )
            emu.key("esc")
            time.sleep(0.5)
            diag_mic_off = emu.diag()
            assert diag_mic_off["es8311_mic_on"] is False, (
                f"Expected ES8311 mic powered down after exiting Microphone Spectrum: {diag_mic_off}"
            )
            # Ensure we are back on Main Menu before navigating to JS Interpreter
            if "READY." in " ".join(emu.screen_json().get("visible_text", [])[-6:]):
                emu.key("esc")
                time.sleep(0.45)

        # 2. Execute /scripts/hello.js via JS Interpreter menu (Run 1; menu strips ".js" -> "hello")
        step_to_menu_item(emu, "JS Interpreter", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("hello", timeout_ms=8000)
        step_to_menu_item(emu, "hello", backend=backend, exact=True)
        emu.key("enter")

        # Wait for interpreter entry + exit in serial log
        deadline = time.monotonic() + (20.0 if backend == "qemu" else 10.0)
        ser = ""
        while time.monotonic() < deadline:
            ser = emu.serial_tail(200)
            if "Exiting interpreter..." in ser:
                break
            time.sleep(0.25)
        assert "Entering interpreter..." in ser, f"JS interpreter never entered; serial={ser[-600:]}"
        assert "Exiting interpreter..." in ser, f"JS interpreter never exited cleanly; serial={ser[-600:]}"

        # 3. Verify returning to Main Menu AND running /scripts/hello.js a SECOND time works
        #    (catches interpreterTaskHandler not reset & serialcmdsTaskHandle double-delete/NULL hazards!)
        time.sleep(0.6 if backend == "native" else 1.2)
        step_to_menu_item(emu, "JS Interpreter", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("hello", timeout_ms=8000)
        step_to_menu_item(emu, "hello", backend=backend, exact=True)
        emu.key("enter")

        deadline2 = time.monotonic() + (20.0 if backend == "qemu" else 10.0)
        while time.monotonic() < deadline2:
            ser = emu.serial_tail(300)
            if ser.count("Exiting interpreter...") >= 2:
                break
            time.sleep(0.25)
        assert ser.count("Exiting interpreter...") >= 2, (
            f"Second JS interpreter run failed/hung; count={ser.count('Exiting interpreter...')}, serial={ser[-600:]}"
        )

        # 4. Verify serialcmdsTaskHandle restarted cleanly after JS exit (responds to serial CLI)
        if backend == "native":
            time.sleep(0.5)
            emu.serial_send("tone 880 50\n")
            time.sleep(0.5)
            ser_post = emu.serial_tail(120)
            assert "COMMAND: tone 880 50" in ser_post, (
                f"Serial CLI did not respond after JS interpreter exit (serialcmdsTaskHandle broken?): {ser_post[-400:]}"
            )

        st = emu.status()
        assert st["status"] == "running" and not st["crashed"]
