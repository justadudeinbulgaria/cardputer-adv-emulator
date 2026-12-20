"""Task 4 Elevation Tests: BLE GATT Explorer, BLE Scan/Anomaly SD CSV Logger & PCAP .hc22000 Export."""

from __future__ import annotations

import struct
import time
from pathlib import Path

import pytest

from cardputer_emu.flash import build_fat32_sd_image
from conftest import boot_to_main_menu, start_cardputer, step_to_menu_item


def _build_beacon_frame(bssid: bytes, ssid: str) -> bytes:
    """Construct an IEEE 802.11 Beacon management frame (type=0, subtype=8 -> FC=0x0080)."""
    bcast = b"\xff\xff\xff\xff\xff\xff"
    hdr = struct.pack("<HH", 0x0080, 0x0000) + bcast + bssid + bssid + struct.pack("<H", 0x0000)
    fixed = struct.pack("<QHH", 12345678, 100, 0x0431)  # 12 bytes fixed params
    ssid_bytes = ssid.encode("utf-8")
    tag_ssid = struct.pack("BB", 0x00, len(ssid_bytes)) + ssid_bytes
    return hdr + fixed + tag_ssid


def _build_wpa2_eapol_frame(
    *,
    bssid: bytes,
    sta: bytes,
    from_ap: bool,
    key_info: int,
    nonce: bytes,
    mic: bytes = b"\x00" * 16,
    key_data: bytes = b"",
) -> bytes:
    """Construct an IEEE 802.11 Data + LLC/SNAP + 802.1X EAPOL-Key frame with ToDS/FromDS."""
    # Type=2 (Data) -> 0x0008; ToDS=0x0100, FromDS=0x0200
    if from_ap:
        fc = 0x0208  # FromDS=1, ToDS=0: Addr1=STA, Addr2=BSSID, Addr3=BSSID
        a1, a2, a3 = sta, bssid, bssid
    else:
        fc = 0x0108  # FromDS=0, ToDS=1: Addr1=BSSID, Addr2=STA, Addr3=BSSID
        a1, a2, a3 = bssid, sta, bssid
    hdr = struct.pack("<HH", fc, 0x0000) + a1 + a2 + a3 + struct.pack("<H", 0x0000)
    snap = bytes([0xAA, 0xAA, 0x03, 0x00, 0x00, 0x00, 0x88, 0x8E])
    body_len = 95 + len(key_data)
    eapol_hdr = struct.pack("!BBH", 2, 3, body_len)
    body = bytearray(body_len)
    body[0] = 2  # RSN descriptor
    struct.pack_into("!H", body, 1, key_info)
    struct.pack_into("!H", body, 3, 16)
    body[13:45] = nonce[:32].ljust(32, b"\x00")
    body[77:93] = mic[:16].ljust(16, b"\x00")
    struct.pack_into("!H", body, 93, len(key_data))
    if key_data:
        body[95 : 95 + len(key_data)] = key_data
    return hdr + snap + eapol_hdr + bytes(body)


def _write_pcap(path: Path, frames: list[bytes]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    out = bytearray(struct.pack("<IHHiIII", 0xA1B2C3D4, 2, 4, 0, 0, 65535, 105))
    for i, fr in enumerate(frames):
        out += struct.pack("<IIII", 1700000000 + i, 0, len(fr), len(fr))
        out += fr
    path.write_bytes(bytes(out))


@pytest.mark.parametrize("backend", ["native"])
def test_ble_gatt_explorer_and_scan_anomaly_sd_csv(tmp_path, backend):
    """Verify:
    1. BLE Scan -> GattTarget -> Attack -> GATT Explorer enumerates services/characteristics
       and writes `/bruce/ble/gatt_001B63112233.txt` on SD.
    2. BLE Scan -> Save CSV to SD writes `/bruce/ble/scan_*.csv` with MAC, OUI vendor (`Apple`), RSSI, name.
    3. BLE Anomaly Monitor -> press Enter saves `/bruce/ble/anomaly_*.csv` with MAC, OUI vendor (`Apple`), peak rate & tags.
    4. --no-sd session handles GATT Explorer without crashing."""
    sd_dir = tmp_path / "ble_sd"
    sd_dir.mkdir(parents=True, exist_ok=True)

    with start_cardputer(tmp_path / "ble_gatt_sess", backend, sd_path=sd_dir) as emu:
        boot_to_main_menu(emu, backend=backend)

        # 00:1B:63 is Apple in built-in OUI table
        emu.inject("ble-adv", mac="00:1B:63:11:22:33", rssi=-47, name="GattTarget", burst=2)
        emu.inject("ble-conn-cfg", connect_rc=0, estalled_count=0)

        # 1. BLE Scan -> GattTarget -> Attack -> GATT Explorer
        step_to_menu_item(emu, "BLE", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("BLE Scan", timeout_ms=6000)
        step_to_menu_item(emu, "BLE Scan", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("GattTarget", timeout_ms=12000)

        step_to_menu_item(emu, "GattTarget", backend=backend)
        emu.key("enter")
        emu.wait_text("Attack", timeout_ms=6000)
        time.sleep(0.35)
        emu.key("enter")
        emu.wait_text("GATT Explorer", timeout_ms=6000)
        step_to_menu_item(emu, "GATT Explorer", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("180f", timeout_ms=6000, case_sensitive=False)
        emu.wait_text("Saved:", timeout_ms=6000)

        gatt_file = sd_dir / "bruce" / "ble" / "gatt_001B63112233.txt"
        assert gatt_file.exists(), f"Expected GATT dump at {gatt_file}"
        gatt_txt = gatt_file.read_text(encoding="utf-8").lower()
        assert "1800" in gatt_txt and "2a00" in gatt_txt and "180f" in gatt_txt and "2a19" in gatt_txt

        emu.key("esc")
        time.sleep(0.4)

        # 2. BLE Scan -> Save CSV to SD
        vis_now = " ".join(emu.screen_json().get("visible_text", []))
        if "Save CSV" not in vis_now and "GattTarget" not in vis_now:
            if "BLE Scan" not in vis_now:
                step_to_menu_item(emu, "BLE", backend=backend, exact=True)
                emu.key("enter")
                emu.wait_text("BLE Scan", timeout_ms=6000)
            step_to_menu_item(emu, "BLE Scan", backend=backend, exact=True)
            emu.inject("ble-adv", mac="00:1B:63:11:22:33", rssi=-47, name="GattTarget", burst=4)
            emu.key("enter")
            emu.wait_text("GattTarget", timeout_ms=12000)

        step_to_menu_item(emu, "Save CSV", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("CSV Saved", timeout_ms=6000)
        time.sleep(0.25)
        emu.key("enter")
        time.sleep(0.35)

        scan_csvs = sorted((sd_dir / "bruce" / "ble").glob("scan_*.csv"))
        assert len(scan_csvs) == 1, f"Expected scan_*.csv in /bruce/ble, got {scan_csvs}"
        scan_csv_text = scan_csvs[0].read_text(encoding="utf-8")
        assert "00:1b:63:11:22:33" in scan_csv_text.lower()
        assert "Apple" in scan_csv_text
        assert "GattTarget" in scan_csv_text

        # Back to BLE menu -> Anomaly Monitor -> inject burst + signatures -> Enter saves CSV
        emu.key("esc")
        time.sleep(0.4)
        vis_ble = " ".join(emu.screen_json().get("visible_text", []))
        if "Anomaly Monitor" not in vis_ble and "Anomaly" not in vis_ble:
            step_to_menu_item(emu, "BLE", backend=backend, exact=True)
            emu.key("enter")
            emu.wait_text("BLE Scan", timeout_ms=6000)
        step_to_menu_item(emu, "Anomaly Monitor", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("BLE ANOMALY", timeout_ms=6000)

        ad_hex = "04ff4c000704ff060003"
        emu.inject("ble-adv", mac="00:1B:63:AA:BB:CC", rssi=-44, raw_ad_hex=ad_hex, burst=14)
        emu.wait_text("BURST", timeout_ms=5000)

        # Press Enter inside Anomaly Monitor to dump CSV to /bruce/ble/anomaly_*.csv
        emu.key("enter")
        emu.wait_text("Saved CSV", timeout_ms=5000)
        anom_csvs = sorted((sd_dir / "bruce" / "ble").glob("anomaly_*.csv"))
        assert len(anom_csvs) == 1, f"Expected anomaly_*.csv in /bruce/ble, got {anom_csvs}"
        anom_text = anom_csvs[0].read_text(encoding="utf-8")
        assert "00:1B:63:AA:BB:CC" in anom_text
        assert "Apple" in anom_text
        assert "FastPair" in anom_text and "SwiftPair" in anom_text and "BURST" in anom_text

        emu.key("esc")
        assert emu.status()["status"] == "running" and not emu.status()["crashed"]

    # 4. --no-sd session: GATT Explorer still works in view-only mode without crashing
    with start_cardputer(tmp_path / "ble_nosd", backend, no_sd=True) as emu:
        emu.wait_text("Press ANY KEY", timeout_ms=10000)
        emu.key("enter")
        emu.wait_text("No SD card detected", timeout_ms=8000)
        boot_to_main_menu(emu, backend=backend, expect_warning=False, expect_new_sd=False)

        emu.inject("ble-adv", mac="00:1B:63:11:22:33", rssi=-47, name="NoSdDev", burst=2)
        step_to_menu_item(emu, "BLE", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("BLE Scan", timeout_ms=6000)
        step_to_menu_item(emu, "BLE Scan", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("NoSdDev", timeout_ms=12000)
        step_to_menu_item(emu, "NoSdDev", backend=backend)
        emu.key("enter")
        emu.wait_text("Attack", timeout_ms=6000)
        time.sleep(0.35)
        emu.key("enter")
        emu.wait_text("GATT Explorer", timeout_ms=6000)
        step_to_menu_item(emu, "GATT Explorer", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("180f", timeout_ms=6000, case_sensitive=False)
        assert emu.status()["status"] == "running" and not emu.status()["crashed"]


@pytest.mark.parametrize("backend", ["native", "qemu"])
def test_pcap_inspector_oui_and_hc22000_export(tmp_path, backend):
    """Seed /bruce/captures/lab_wpa2.pcap with Beacon ('BruceLab5G', BSSID 00:1B:63:44:55:66 = Apple)
    + M1/M2/M3/M4 EAPOL handshake, inspect on device, press Enter to export, and validate the
    resulting Hashcat 22000 `WPA*02*...*00` (MESSAGE_PAIR_M12E2) line and summary report on both native and QEMU!"""
    bssid = b"\x00\x1b\x63\x44\x55\x66"
    sta = b"\x24\x77\x03\x77\x88\x99"
    anonce = bytes(range(1, 33))
    snonce = bytes(range(33, 65))
    mic = bytes.fromhex("aabbccddeeff00112233445566778899")
    rsn_ie = bytes([0x30, 0x14]) + bytes(range(20))

    frames = [
        _build_beacon_frame(bssid, "BruceLab5G"),
        _build_wpa2_eapol_frame(bssid=bssid, sta=sta, from_ap=True, key_info=0x008A, nonce=anonce),
        _build_wpa2_eapol_frame(
            bssid=bssid, sta=sta, from_ap=False, key_info=0x010A, nonce=snonce, mic=mic, key_data=rsn_ie
        ),
        _build_wpa2_eapol_frame(
            bssid=bssid, sta=sta, from_ap=True, key_info=0x13CA, nonce=anonce, mic=b"\x11" * 16, key_data=rsn_ie
        ),
        _build_wpa2_eapol_frame(bssid=bssid, sta=sta, from_ap=False, key_info=0x030A, nonce=b"\x00" * 32, mic=b"\x22" * 16),
    ]

    seed_dir = tmp_path / f"pcap_exp_{backend}"
    _write_pcap(seed_dir / "bruce" / "captures" / "lab_wpa2.pcap", frames)
    sd_img = tmp_path / "pcap_exp_sd.img"
    sd_arg = build_fat32_sd_image(sd_img, size_mb=64, seed_dir=seed_dir) if backend == "qemu" else seed_dir

    with start_cardputer(tmp_path / f"sess_exp_{backend}", backend, sd_path=sd_arg) as emu:
        boot_to_main_menu(emu, backend=backend)

        step_to_menu_item(emu, "WiFi", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("Sniffers", timeout_ms=6000)
        step_to_menu_item(emu, "Sniffers", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("PCAP Inspect", timeout_ms=6000)
        step_to_menu_item(emu, "PCAP Inspect", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("lab_wpa2", timeout_ms=8000)
        time.sleep(0.35 if backend == "native" else 0.7)
        step_to_menu_item(emu, "lab_wpa2.pcap", backend=backend)
        emu.key("enter")
        emu.wait_text("M1:1 M2:1 M3:1 M4:1 OK", timeout_ms=8000)

        vis_tokens = emu.screen_json().get("visible_text", [])
        vis = " ".join(vis_tokens)
        assert "Apple" in vis or "Apple" in "".join(vis_tokens), (
            f"Expected Apple OUI vendor in PCAP Inspect: {vis}"
        )

        # Press Enter to export summary + .hc22000 to /bruce/captures/
        emu.key("enter")
        emu.wait_text("Exported", timeout_ms=8000)
        time.sleep(0.25 if backend == "native" else 0.6)
        emu.key("enter")
        time.sleep(0.35 if backend == "native" else 0.7)
        emu.key("esc")

    if backend == "native":
        hc_path = seed_dir / "bruce" / "captures" / "lab_wpa2.hc22000"
        sum_path = seed_dir / "bruce" / "captures" / "lab_wpa2_summary.txt"
        assert hc_path.exists(), f"Expected exported .hc22000 at {hc_path}"
        assert sum_path.exists(), f"Expected exported summary at {sum_path}"
        assert "BruceLab5G" in sum_path.read_text(encoding="utf-8")
        hc_line = hc_path.read_text(encoding="utf-8").strip().splitlines()[0]
    else:
        # Locate exported WPA*02*...*02 line written into QEMU's FAT32 MicroSD image!
        raw_img = sd_img.read_bytes()
        marker = b"WPA*02*aabbccddeeff00112233445566778899*"
        idx = raw_img.find(marker)
        assert idx >= 0, "Expected WPA*02* hashcat line persisted to QEMU FAT32 SD image!"
        end_idx = raw_img.find(b"\n", idx)
        hc_line = raw_img[idx:end_idx].decode("ascii").strip()

    parts = hc_line.split("*")
    assert len(parts) == 9, f"Expected 9 '*'-separated hc22000 fields, got {len(parts)}: {hc_line}"
    assert parts[0] == "WPA"
    assert parts[1] == "02"
    assert parts[2] == mic.hex()
    assert parts[3] == bssid.hex()
    assert parts[4] == sta.hex()
    assert parts[5] == b"BruceLab5G".hex()
    assert parts[6] == anonce.hex()
    m2_eapol = bytes.fromhex(parts[7])
    assert len(m2_eapol) == 4 + 95 + len(rsn_ie)
    # Bytes 81..97 (the 16-byte Key MIC inside M2 EAPOL) MUST be zeroed for Hashcat 22000!
    assert m2_eapol[81:97] == b"\x00" * 16
    assert parts[8] == "00"
