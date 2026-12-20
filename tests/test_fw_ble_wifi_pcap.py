"""Pass 2 Firmware Tests: BLE Scan/Attacks/Anomaly Monitor, WiFi/PCAP Inspector, and Malformed-Input Fuzzing."""

from __future__ import annotations

import struct
import time
from pathlib import Path

import pytest

from cardputer_emu.flash import build_fat32_sd_image
from conftest import boot_to_main_menu, start_cardputer, step_to_menu_item


def _build_eapol_80211_frame(bssid: bytes, key_info: int, key_data_len: int) -> bytes:
    """Construct a valid IEEE 802.11 Data + LLC/SNAP + 802.1X EAPOL-Key frame."""
    # 24-byte 802.11 Data header: FC=0x0800, Dur=0, Addr1=STA, Addr2=BSSID, Addr3=BSSID, Seq=0
    sta = b"\x00\x11\x22\x33\x44\x55"
    hdr = struct.pack("<HH", 0x0008, 0x0000) + sta + bssid + bssid + struct.pack("<H", 0x0000)
    snap = bytes([0xAA, 0xAA, 0x03, 0x00, 0x00, 0x00, 0x88, 0x8E])
    # 4-byte EAPOL header: version=2, type=3 (Key), body_len = 95 + key_data_len
    body_len = 95 + key_data_len
    eapol_hdr = struct.pack("!BBH", 2, 3, body_len)
    # 95-byte EAPOL-Key descriptor body:
    #   [0]    descriptor type = 2 (RSN)
    #   [1..2] key_info (big-endian)
    #   [3..4] key_len = 16
    #   [5..12] replay_counter
    #   [13..44] nonce (32B)
    #   [45..60] key_iv (16B)
    #   [61..68] key_rsc (8B)
    #   [69..76] reserved (8B)
    #   [77..92] key_mic (16B)
    #   [93..94] key_data_len (big-endian)
    body = bytearray(95 + key_data_len)
    body[0] = 2
    struct.pack_into("!H", body, 1, key_info)
    struct.pack_into("!H", body, 3, 16)
    struct.pack_into("!H", body, 93, key_data_len)
    return hdr + snap + eapol_hdr + bytes(body)


def _write_pcap(path: Path, frames: list[bytes]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    # libpcap global header (24 bytes): magic, ver_major=2, ver_minor=4, zone=0, sigfigs=0, snaplen=65535, linktype=105 (802.11)
    out = bytearray(struct.pack("<IHHiIII", 0xA1B2C3D4, 2, 4, 0, 0, 65535, 105))
    for i, fr in enumerate(frames):
        out += struct.pack("<IIII", 1700000000 + i, 0, len(fr), len(fr))
        out += fr
    path.write_bytes(bytes(out))


def _seed_pcap_dir(sd_dir: Path) -> None:
    pcap_dir = sd_dir / "BruceModPCAP"
    pcap_dir.mkdir(parents=True, exist_ok=True)

    # 1. Valid 4-way WPA2 handshake (M1, M2, M3, M4)
    bssid = b"\xDE\xAD\xBE\xEF\x12\x34"
    # Key Info bits: Install=0x0040, Ack=0x0080, MIC=0x0100, Secure=0x0200, Pairwise=0x0008, Version=2
    m1 = _build_eapol_80211_frame(bssid, 0x008A, 0)    # Ack=1, MIC=0
    m2 = _build_eapol_80211_frame(bssid, 0x010A, 22)   # Ack=0, MIC=1, Install=0, Secure=0, keyDataLen=22
    m3 = _build_eapol_80211_frame(bssid, 0x13CA, 56)   # Ack=1, MIC=1, Install=1, Secure=1
    m4 = _build_eapol_80211_frame(bssid, 0x030A, 0)    # Ack=0, MIC=1, Install=0, Secure=1, keyDataLen=0
    _write_pcap(pcap_dir / "valid_4way.pcap", [m1, m2, m3, m4])

    # 2. Truncated 10-byte global header
    (pcap_dir / "trunc_hdr.pcap").write_bytes(b"\xd4\xc3\xb2\xa1\x02\x00\x04\x00\x00\x00")

    # 3. Truncated packet record (incl_len=500 > 20 bytes remaining)
    hdr = struct.pack("<IHHiIII", 0xA1B2C3D4, 2, 4, 0, 0, 65535, 105)
    bad_rec = struct.pack("<IIII", 1700000000, 0, 500, 500) + (b"\xAA" * 20)
    (pcap_dir / "trunc_pkt.pcap").write_bytes(hdr + bad_rec)

    # 4. Empty 0-packet valid PCAP
    _write_pcap(pcap_dir / "empty.pcap", [])


@pytest.mark.parametrize("backend", ["native"])
def test_ble_scan_and_attack_actions_including_l2cap_estalled(tmp_path, backend):
    """Inject BLE target + ESTALLED config, open BLE Scan -> Attack menu -> Connect Flood,
    Directed Adv Spam, and L2CAP Echo Flood (verifying ESTALLED recovery and clean Esc exit)."""
    with start_cardputer(tmp_path / f"ble_atk_{backend}", backend) as emu:
        boot_to_main_menu(emu, backend=backend)

        # Inject target BLE device and configure L2CAP to hit 3 BLE_HS_ESTALLED credit pauses
        emu.inject("ble-adv", mac="AA:BB:CC:11:22:33", rssi=-48, name="TestTarget", burst=2)
        emu.inject("ble-conn-cfg", connect_rc=0, estalled_count=3)

        step_to_menu_item(emu, "BLE", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("BLE Scan", timeout_ms=6000)
        step_to_menu_item(emu, "BLE Scan", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("TestTarget", timeout_ms=12000)

        # Open ble_info -> Enter opens ble_attack_menu
        step_to_menu_item(emu, "TestTarget", backend=backend)
        emu.key("enter")
        emu.wait_text("Attack", timeout_ms=6000)
        time.sleep(0.4)
        emu.key("enter")
        emu.wait_text("Connect Flood", timeout_ms=6000)

        # 1. Connect Flood
        step_to_menu_item(emu, "Connect Flood", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("Connect Flood", timeout_ms=6000)
        time.sleep(0.5)
        emu.key("esc")
        time.sleep(0.5)

        def _open_attack_menu():
            vis_tail = " ".join(emu.screen_json().get("visible_text", [])[-6:])
            if "Directed Adv Spam" in vis_tail:
                return
            if "TestTarget" not in vis_tail:
                if "BLE Scan" not in vis_tail:
                    step_to_menu_item(emu, "BLE", backend=backend, exact=True)
                    emu.key("enter")
                    emu.wait_text("BLE Scan", timeout_ms=6000)
                    time.sleep(0.3)
                emu.inject("ble-adv", mac="AA:BB:CC:11:22:33", rssi=-48, name="TestTarget", burst=2)
                step_to_menu_item(emu, "BLE Scan", backend=backend, exact=True)
                emu.key("enter")
                emu.wait_text("TestTarget", timeout_ms=12000)
                time.sleep(0.3)
            step_to_menu_item(emu, "TestTarget", backend=backend)
            emu.key("enter")
            emu.wait_text("Attack", timeout_ms=6000)
            time.sleep(0.55)
            emu.key("enter")
            emu.wait_text("Connect Flood", timeout_ms=6000)

        # 2. Directed Adv Spam
        _open_attack_menu()
        step_to_menu_item(emu, "Directed Adv Spam", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("Directed Adv", timeout_ms=6000)
        time.sleep(0.5)
        emu.key("esc")
        time.sleep(0.5)

        # 3. L2CAP Echo (PSM 0x25) with BLE_HS_ESTALLED credit pause recovery
        _open_attack_menu()
        step_to_menu_item(emu, "L2CAP Echo (PSM 0x25)", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("L2CAP Flood", timeout_ms=6000)
        time.sleep(0.6)
        emu.key("esc")
        time.sleep(0.4)

        st = emu.status()
        assert st["status"] == "running" and not st["crashed"]


@pytest.mark.parametrize("backend", ["native"])
def test_ble_anomaly_monitor_burst_and_spam_signatures(tmp_path, backend):
    """Inject >8/s burst + Apple (0x004C), SwiftPair (0x0006), FastPair (0xFE2C), and
    Samsung (0x0075/0xFD5A) advertisements into BLE Anomaly Monitor, verify tagging,
    and verify BLE Scan still works cleanly after exiting Anomaly Monitor."""
    with start_cardputer(tmp_path / f"ble_anom_{backend}", backend) as emu:
        boot_to_main_menu(emu, backend=backend)
        step_to_menu_item(emu, "BLE", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("BLE Scan", timeout_ms=6000)
        step_to_menu_item(emu, "Anomaly Monitor", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("BLE ANOMALY", timeout_ms=6000)

        # Inject burst (>8/s) carrying Apple 0x004C + SwiftPair 0x0006 + FastPair 0xFE2C + Samsung 0x0075
        # Raw AD elements:
        #   0x04 0xFF 0x4C 0x00 0x07  (Apple)
        #   0x04 0xFF 0x06 0x00 0x03  (SwiftPair)
        #   0x04 0x16 0x2C 0xFE 0x01  (Google FastPair)
        #   0x04 0xFF 0x75 0x00 0x42  (Samsung)
        ad_hex = "04ff4c000704ff06000304162cfe0104ff750042"
        emu.inject("ble-adv", mac="DE:AD:BE:EF:00:01", rssi=-45, raw_ad_hex=ad_hex, burst=14)
        # Also inject Samsung EasySetup 0xFD5A from a second MAC
        emu.inject("ble-adv", mac="DE:AD:BE:EF:00:02", rssi=-52, raw_ad_hex="04165afd01", burst=3)

        # Wait past the 1s stats aggregation tick
        emu.wait_text("BURST", timeout_ms=5000)
        vis = " ".join(emu.screen_json().get("visible_text", []))
        assert "FastPair" in vis and "SwiftPair" in vis and "EasySetup" in vis and "BURST" in vis, (
            f"Expected all BLE anomaly tags in visible_text, got: {vis}"
        )

        # Exit Anomaly Monitor cleanly
        emu.key("esc")
        time.sleep(0.5)
        st = emu.status()
        assert st["status"] == "running" and not st["crashed"]

        # Verify subsequent BLE Scan still retains results (Anomaly Monitor must restore maxResults & callbacks)
        emu.inject("ble-adv", mac="11:22:33:44:55:66", rssi=-50, name="PostAnomDev", burst=2)
        vis_after = " ".join(emu.screen_json().get("visible_text", []))
        if "BLE Scan" not in vis_after:
            step_to_menu_item(emu, "BLE", backend=backend, exact=True)
            emu.key("enter")
            emu.wait_text("BLE Scan", timeout_ms=6000)
        step_to_menu_item(emu, "BLE Scan", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("PostAnomDev", timeout_ms=10000)


@pytest.mark.parametrize("backend", ["native", "qemu"])
def test_wifi_scan_and_pcap_inspector_valid_and_malformed(tmp_path, backend):
    """Seed SD /BruceModPCAP/ with a valid 4-way WPA2 handshake PCAP + 3 malformed PCAPs
    (10-byte truncated header, incl_len > remaining, 0-packet empty).
    Asserts M1:1 M2:1 M3:1 M4:1 OK (catches pcap_inspector.cpp 4-byte EAPOL offset bug!)
    and verifies malformed PCAPs do not crash on either native or QEMU."""
    seed_dir = tmp_path / f"seed_{backend}"
    _seed_pcap_dir(seed_dir)
    if backend == "qemu":
        sd_arg: Path = build_fat32_sd_image(tmp_path / "pcap_sd.img", size_mb=64, seed_dir=seed_dir)
    else:
        sd_arg = seed_dir

    with start_cardputer(tmp_path / f"pcap_{backend}", backend, sd_path=sd_arg) as emu:
        boot_to_main_menu(emu, backend=backend)

        if backend == "native":
            emu.inject("wifi-ap", ssid="LabWPA2", bssid="DE:AD:BE:EF:12:34", ch=6, rssi=-42, auth=3)

        # Navigate WiFi -> Sniffers -> PCAP Inspect
        step_to_menu_item(emu, "WiFi", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("Sniffers", timeout_ms=6000)
        step_to_menu_item(emu, "Sniffers", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("PCAP Inspect", timeout_ms=6000)
        step_to_menu_item(emu, "PCAP Inspect", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text(".pcap", timeout_ms=8000)
        time.sleep(0.35 if backend == "native" else 0.7)

        # 1. Inspect valid_4way.pcap -> MUST classify M1:1 M2:1 M3:1 M4:1 OK!
        step_to_menu_item(emu, "valid_4way.pcap", backend=backend)
        emu.key("enter")
        emu.wait_text("M1:", timeout_ms=8000)
        time.sleep(0.35 if backend == "native" else 0.7)
        vis_tokens = emu.screen_json().get("visible_text", [])
        vis_valid = " ".join(vis_tokens)
        vis_compact = "".join(vis_tokens)
        assert "DE:AD:BE:EF:12:34" in vis_valid or "DE:AD:BE:EF:12:34" in vis_compact, (
            f"Expected BSSID in PCAP output: {vis_valid}"
        )
        assert "M1:1 M2:1 M3:1 M4:1 OK" in vis_valid, (
            f"Expected complete 4-way handshake 'M1:1 M2:1 M3:1 M4:1 OK', got: {vis_valid}"
        )
        emu.key("esc")
        time.sleep(0.5 if backend == "native" else 0.9)

        # Re-open PCAP Inspect for each malformed PCAP (no crash, clean error/0 packets)
        for fname, expect_tok, needs_esc in (
            ("trunc_hdr.pcap", "Bad PCAP", False),
            ("trunc_pkt.pcap", "Packets: 0", True),
            ("empty.pcap", "Packets: 0", True),
        ):
            # After exiting showInspection(), pcapInspectorMenu() returns to Main Menu (or Sniffers)
            vis_tail = " ".join(emu.screen_json().get("visible_text", [])[-8:])
            if "PCAP Inspect" not in vis_tail:
                if "Sniffers" not in vis_tail:
                    step_to_menu_item(emu, "WiFi", backend=backend, exact=True)
                    emu.key("enter")
                    emu.wait_text("Sniffers", timeout_ms=6000)
                step_to_menu_item(emu, "Sniffers", backend=backend, exact=True)
                emu.key("enter")
                emu.wait_text("PCAP Inspect", timeout_ms=6000)
            step_to_menu_item(emu, "PCAP Inspect", backend=backend, exact=True)
            emu.key("enter")
            emu.wait_text(".pcap", timeout_ms=8000)
            time.sleep(0.35 if backend == "native" else 0.7)

            step_to_menu_item(emu, fname, backend=backend)
            emu.key("enter")
            emu.wait_text(expect_tok, timeout_ms=8000)
            if needs_esc:
                emu.key("esc")
                time.sleep(0.45 if backend == "native" else 0.8)
            else:
                time.sleep(1.8)  # displayError("Bad PCAP") auto-returns after delay(1500)

        st = emu.status()
        assert st["status"] == "running" and not st["crashed"]


@pytest.mark.parametrize("backend", ["native"])
def test_malformed_pcap_ble_and_nmea_inputs_do_not_crash(tmp_path, backend):
    """Fuzz truncated/oversized BLE AD elements, malformed/overlong NMEA sentences on ADV GPS UART,
    and malformed non-numeric serial CLI input (catches sound_commands.cpp std::stoul uncaught throw)."""
    with start_cardputer(tmp_path / f"fuzz_{backend}", backend) as emu:
        boot_to_main_menu(emu, backend=backend)

        # 1. Malformed serial CLI command: `tone abc def` must NOT crash via uncaught std::invalid_argument!
        emu.serial_send("tone abc def\n")
        time.sleep(0.5)
        st = emu.status()
        assert st["status"] == "running" and not st["crashed"], f"Firmware crashed on malformed tone CLI: {st}"

        # 2. Malformed/truncated BLE AD elements in Anomaly Monitor (AD len > remaining, len=0, len=1)
        step_to_menu_item(emu, "BLE", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("BLE Scan", timeout_ms=6000)
        step_to_menu_item(emu, "Anomaly Monitor", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("BLE ANOMALY", timeout_ms=6000)

        for bad_ad in (
            "ff",                      # len=255 with 0 bytes left
            "ff4c00",                  # len=255 with 2 bytes left
            "00000000",                # zero-length AD elements
            "01ff",                    # len=1, type=0xFF, 0 data bytes (DL=0)
            "02ff4c",                  # len=2, type=0xFF, 1 data byte (DL=1 < 2)
            "0216fe",                  # len=2, type=0x16, 1 data byte (DL=1 < 2)
            "1eff" + "41" * 29,        # max 31-byte AD payload
        ):
            emu.inject("ble-adv", mac="BA:AD:F0:0D:00:01", rssi=-60, raw_ad_hex=bad_ad, burst=3)
        time.sleep(1.3)
        emu.key("esc")
        time.sleep(0.4)
        st = emu.status()
        assert st["status"] == "running" and not st["crashed"]

        # 3. Malformed / bad-checksum / missing-field / 400-byte overlong NMEA on ADV GPS UART
        for bad_nmea in (
            "$GPGGA,,,,,,0,00,,,M,,M,,*00",
            "$GPRMC,INVALID,BAD,CHECKSUM*FF",
            "$GPXXX," + ("A" * 400) + "*12",
            "NOT_EVEN_NMEA_GARBAGE_!@#$%^&*()",
            "$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*47",
        ):
            emu.inject("gps", nmea=bad_nmea)

        step_to_menu_item(emu, "GPS", backend=backend, exact=True)
        emu.key("enter")
        emu.wait_text("GPS Info", timeout_ms=6000)
        step_to_menu_item(emu, "GPS Info", backend=backend, exact=True)
        emu.key("enter")
        time.sleep(1.2)
        emu.key("esc")
        time.sleep(0.4)

        st = emu.status()
        assert st["status"] == "running" and not st["crashed"]
