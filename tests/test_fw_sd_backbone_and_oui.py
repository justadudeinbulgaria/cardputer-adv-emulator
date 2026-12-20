"""Task 2 Elevation Tests: Unified /bruce/ SD Backbone, O(log N) SD OUI Lookup & SD Config Snapshots."""

from __future__ import annotations

import struct
import time
from pathlib import Path

import pytest

from cardputer_emu.flash import build_fat32_sd_image
from conftest import boot_to_main_menu, start_cardputer, step_to_menu_item
from test_fw_ble_wifi_pcap import _build_eapol_80211_frame, _write_pcap


def _seed_sd_backbone(sd_dir: Path) -> None:
    # 1. Seed a JS script inside /bruce/scripts/ AND a legacy script in /scripts/ to prove coexistence!
    bscripts = sd_dir / "bruce" / "scripts"
    bscripts.mkdir(parents=True, exist_ok=True)
    (bscripts / "bruce_sd_tool.js").write_text('console.log("BRUCE_SD_BACKBONE_OK");\n', encoding="utf-8")
    lscripts = sd_dir / "scripts"
    lscripts.mkdir(parents=True, exist_ok=True)
    (lscripts / "legacy_ok.js").write_text('console.log("LEGACY_SCRIPTS_OK");\n', encoding="utf-8")

    # 2. Seed a sorted 500-entry /bruce/oui.txt containing custom OUI AA1122 -> CyberLab
    oui_lines: list[tuple[int, str]] = []
    for idx in range(1, 500):
        prefix = (idx * 0x004111) & 0xFFFFFF
        if prefix == 0xAA1122:
            continue
        oui_lines.append((prefix, f"Vendor{idx:03d}"))
    oui_lines.append((0xAA1122, "CyberLab"))
    oui_lines.sort(key=lambda kv: kv[0])
    (sd_dir / "bruce" / "oui.txt").write_text(
        "".join(f"{p:06X} {name}\n" for p, name in oui_lines),
        encoding="utf-8",
    )

    # 3. Seed a valid 4-way handshake PCAP in /bruce/captures/ using BSSID AA:11:22:33:44:55
    bcap = sd_dir / "bruce" / "captures"
    bcap.mkdir(parents=True, exist_ok=True)
    bssid = b"\xAA\x11\x22\x33\x44\x55"
    frames = [
        _build_eapol_80211_frame(bssid, 0x008A, 0),
        _build_eapol_80211_frame(bssid, 0x010A, 22),
        _build_eapol_80211_frame(bssid, 0x13CA, 56),
        _build_eapol_80211_frame(bssid, 0x030A, 0),
    ]
    _write_pcap(bcap / "bruce_cap.pcap", frames)


@pytest.mark.parametrize("backend", ["native", "qemu"])
def test_unified_bruce_sd_paths_and_binary_search_oui_lookup(tmp_path, backend):
    """Verify /bruce/scripts/ is discovered by JS Interpreter, /bruce/captures/ is discovered by PCAP Inspect,
    and /bruce/oui.txt resolves custom 24-bit prefix AA:11:22 -> 'CyberLab' via O(log N) SD binary search."""
    seed_dir = tmp_path / f"sd_bb_{backend}"
    _seed_sd_backbone(seed_dir)
    sd_arg = build_fat32_sd_image(tmp_path / "bb_sd.img", size_mb=64, seed_dir=seed_dir) if backend == "qemu" else seed_dir

    with start_cardputer(tmp_path / f"sess_bb_{backend}", backend, sd_path=sd_arg) as emu:
        boot_to_main_menu(emu, backend=backend)

        # 1. JS Interpreter finds /bruce/scripts/bruce_sd_tool.js ("bruce_sd_tool") alongside legacy /scripts/legacy_ok.js
        step_to_menu_item(emu, "JS Interpreter", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("bruce_sd_", timeout_ms=8000)
        emu.wait_text("legacy_ok", timeout_ms=4000)
        step_to_menu_item(emu, "bruce_sd_tool", backend=backend, exact=True)
        emu.key("enter")

        deadline = time.monotonic() + (20.0 if backend == "qemu" else 10.0)
        ser = ""
        while time.monotonic() < deadline:
            ser = emu.serial_tail(200)
            if "Exiting interpreter..." in ser:
                break
            time.sleep(0.25)
        assert "Exiting interpreter..." in ser, f"Script from /bruce/scripts did not complete; serial={ser[-400:]}"

        boot_to_main_menu(emu, backend=backend, expect_warning=False, expect_new_sd=False)

        # 2. PCAP Inspect finds /bruce/captures/bruce_cap.pcap AND displays CyberLab from /bruce/oui.txt!
        step_to_menu_item(emu, "WiFi", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("Sniffers", timeout_ms=6000)
        step_to_menu_item(emu, "Sniffers", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("PCAP Inspect", timeout_ms=6000)
        step_to_menu_item(emu, "PCAP Inspect", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("bruce_cap", timeout_ms=8000)
        time.sleep(0.35 if backend == "native" else 0.7)
        step_to_menu_item(emu, "bruce_cap.pcap", backend=backend)
        emu.key("enter")
        emu.wait_text("M1:1 M2:1 M3:1 M4:1 OK", timeout_ms=8000)
        time.sleep(0.35 if backend == "native" else 0.7)

        vis_tokens = emu.screen_json().get("visible_text", [])
        vis_joined = " ".join(vis_tokens)
        vis_compact = "".join(vis_tokens)
        assert "CyberLab" in vis_joined or "CyberLab" in vis_compact, (
            f"Expected SD OUI vendor 'CyberLab' for AA:11:22 in PCAP Inspect output: {vis_joined}"
        )
        emu.key("esc")


@pytest.mark.parametrize("backend", ["native"])
def test_corrupt_oui_file_and_sd_config_snapshots_and_no_sd_safety(tmp_path, backend):
    """Verify corrupt/overlong /bruce/oui.txt does not crash or hang ouiLookup(),
    and Config -> SD Snapshots saves, lists, and restores a named profile (and handles --no-sd safely)."""
    seed_dir = tmp_path / "corrupt_sd"
    (seed_dir / "bruce" / "captures").mkdir(parents=True, exist_ok=True)
    # Seed malformed / overlong / unsorted lines in /bruce/oui.txt
    bad_oui = (
        "\n\nGARBAGE_NOT_HEX\n"
        + ("Z" * 300) + "\n"
        + "FFFFFF LastVendor\n"
        + "000001 OutOfOrderVendor\n"
    )
    (seed_dir / "bruce" / "oui.txt").write_text(bad_oui, encoding="utf-8")
    bssid = b"\xAA\x11\x22\x33\x44\x55"
    _write_pcap(seed_dir / "bruce" / "captures" / "c.pcap", [_build_eapol_80211_frame(bssid, 0x008A, 0)])

    with start_cardputer(tmp_path / "snap_sess", backend, sd_path=seed_dir) as emu:
        boot_to_main_menu(emu, backend=backend)

        # 1. Inspecting PCAP with corrupt /bruce/oui.txt must not crash or hang
        step_to_menu_item(emu, "WiFi", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("Sniffers", timeout_ms=6000)
        step_to_menu_item(emu, "Sniffers", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("PCAP Inspect", timeout_ms=6000)
        step_to_menu_item(emu, "PCAP Inspect", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("c.pcap", timeout_ms=6000)
        step_to_menu_item(emu, "c.pcap", backend=backend)
        emu.key("enter")
        emu.wait_text("M1:1", timeout_ms=6000)
        emu.key("esc")
        time.sleep(0.45)

        # 2. Config -> SD Snapshots -> Save Snapshot ("field") -> toggle Debug Info -> Restore "field"
        step_to_menu_item(emu, "Config", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("Display & UI", timeout_ms=6000)
        step_to_menu_item(emu, "SD Snapshots", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("Save Snapshot", timeout_ms=6000)
        step_to_menu_item(emu, "Save Snapshot", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("Snapshot name", timeout_ms=6000)
        time.sleep(0.3)
        emu.type_text("field")
        time.sleep(0.25)
        emu.key("enter")
        emu.wait_text("Saved", timeout_ms=6000)
        time.sleep(0.25)
        emu.key("enter")
        time.sleep(0.35)

        snap_file = seed_dir / "bruce" / "configs" / "field.conf"
        assert snap_file.exists(), f"Expected saved snapshot at {snap_file}"
        assert '"debugMode": false' in snap_file.read_text(encoding="utf-8")

        # Toggle Debug Info ON in Config -> Display & UI, then restore "field" snapshot
        emu.key("esc")
        time.sleep(0.35)
        step_to_menu_item(emu, "Display & UI", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("Brightness", timeout_ms=6000)
        step_to_menu_item(emu, "Debug Info", backend=backend, exact=True)
        emu.key("enter")
        time.sleep(0.3)
        emu.key("esc")
        time.sleep(0.35)

        lfs_conf = tmp_path / "snap_sess" / "native_lfs" / "brucemod.conf"
        if not lfs_conf.exists():
            lfs_conf = tmp_path / "snap_sess" / "native_lfs" / "bruce.conf"
        assert '"debugMode": true' in lfs_conf.read_text(encoding="utf-8")

        # Restore "field" snapshot -> debugMode returns to false!
        step_to_menu_item(emu, "SD Snapshots", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("Save Snapshot", timeout_ms=6000)
        step_to_menu_item(emu, "Restore: field", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("Restored", timeout_ms=6000)
        time.sleep(0.25)
        emu.key("enter")
        assert '"debugMode": false' in lfs_conf.read_text(encoding="utf-8")

    # 3. --no-sd session: opening Config -> SD Snapshots handles missing SD cleanly without crash
    with start_cardputer(tmp_path / "nosd_snap", backend, no_sd=True) as emu:
        emu.wait_text("Press ANY KEY", timeout_ms=10000)
        emu.key("enter")
        emu.wait_text("No SD card detected", timeout_ms=8000)
        boot_to_main_menu(emu, backend=backend, expect_warning=False, expect_new_sd=False)
        step_to_menu_item(emu, "Config", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("Display & UI", timeout_ms=6000)
        step_to_menu_item(emu, "SD Snapshots", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("SD not mounted", timeout_ms=6000)
        assert emu.status()["status"] == "running"
