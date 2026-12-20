from cardputer_emu.client import CardputerSession
from conftest import QEMU_BRIDGE_BIN, QEMU_BRIDGE_ELF, REPO_ROOT


def test_production_env_builds_elf_and_qemu_env_receives_virtual_ble_adv(tmp_path):
    prod_elf = REPO_ROOT / ".pio" / "build" / "m5stack-cardputer" / "firmware.elf"
    qemu_elf = QEMU_BRIDGE_ELF
    qemu_bin = QEMU_BRIDGE_BIN

    assert prod_elf.exists(), f"Missing production ELF: {prod_elf}"
    assert qemu_elf.exists(), f"Missing QEMU bridge ELF: {qemu_elf}"
    assert qemu_bin.exists(), f"Missing merged QEMU bridge binary: {qemu_bin}"

    with CardputerSession(session_dir=tmp_path) as emu:
        emu.start(
            backend="qemu",
            profile="adv",
            firmware_bin=str(qemu_bin),
            elf_path=str(qemu_elf),
            fresh_flash=True,
        )
        # QEMU bridge streams tft_logger strings AND free_heap over MMIO 0x600DF000!
        emu.wait_text("WARNING", timeout_ms=25000)
        diag = emu.diag()
        assert 0 < diag["free_heap"] <= 327680
        assert diag["elf_path"] == str(qemu_elf)

        # Inject a virtual WiFi AP and BLE advertisement into the QEMU MMIO radio ring
        res_ap = emu.inject("wifi-ap", ssid="QemuLabAP", bssid="02:11:22:33:44:55", ch=6, rssi=-48, auth=3)
        assert res_ap["ok"]
        res_ble = emu.inject("ble-adv", mac="AA:BB:CC:11:22:33", rssi=-52, name="QemuBeacon", burst=1)
        assert res_ble["ok"]

        # Confirm firmware actually drained the 0x600DF000 MMIO virtual radio RX FIFO
        import time
        deadline = time.monotonic() + 5.0
        ser = ""
        while time.monotonic() < deadline:
            ser = emu.serial_tail(120)
            if "QEMU_BRIDGE: rx ble_adv count=1" in ser:
                break
            time.sleep(0.15)
        assert "QEMU_BRIDGE: rx ble_adv count=1" in ser, (
            f"QEMU bridge firmware did not log receipt of MMIO ble-adv packet; serial={ser[-400:]}"
        )

        emu.key("enter")
        diag2 = emu.diag()
        assert 0 < diag2["free_heap"] <= 327680


def test_repo1_zero_emu_ifdefs_flash_script_safety_and_diag_hud_js(tmp_path):
    """Regression test for Final Review Issues #3, #6, #7:
    1. Repo 1 src/, lib/, boards/ must have ZERO CARDPUTER_QEMU_BRIDGE / qemu_mmio_bridge / __EMSCRIPTEN__ lines.
    2. scripts/flash-cardputer-adv.sh must reject app-only 0x10000 binaries and non-0x3F size/freq headers.
    3. sd_files/scripts/system_diag_hud.js must use BruceMod's device & dialog mquickjs modules and output Battery + Heap.
    """
    import shutil
    import subprocess
    import time
    from conftest import boot_to_main_menu, start_cardputer

    # 1. Zero emulator/WASM #ifdefs or includes in Repo 1 hardware source tree
    grep_res = subprocess.run(
        [
            "git",
            "-C",
            str(REPO_ROOT),
            "grep",
            "-n",
            "-iE",
            "CARDPUTER_QEMU_BRIDGE|qemu_mmio_bridge|__EMSCRIPTEN__|cardputer.emu",
            "--",
            "src",
            "lib",
            "boards",
        ],
        capture_output=True,
        text=True,
    )
    assert grep_res.stdout.strip() == "", f"Found emulator references in Repo 1:\n{grep_res.stdout}"

    # 2. flash-cardputer-adv.sh header & app-only @ 0x0 safety checks
    flash_sh = REPO_ROOT / "scripts" / "flash-cardputer-adv.sh"
    merged_bytes = (REPO_ROOT / "Bruce-m5stack-cardputer.bin").read_bytes()

    bad_freq = tmp_path / "bad_freq.bin"
    b_freq = bytearray(merged_bytes[:0x12000])
    b_freq[3] = 0x20  # 4MB/40MHz instead of 0x3F 8MB/80MHz
    bad_freq.write_bytes(b_freq)
    r_freq = subprocess.run(["bash", str(flash_sh), "--port", "/dev/null", str(bad_freq)], capture_output=True, text=True)
    assert r_freq.returncode != 0 and "0x3f" in (r_freq.stderr + r_freq.stdout).lower()

    app_only = tmp_path / "app_only_firmware.bin"
    app_only.write_bytes(merged_bytes[0x10000:0x30000])
    r_app = subprocess.run(["bash", str(flash_sh), "--port", "/dev/null", str(app_only)], capture_output=True, text=True)
    assert r_app.returncode != 0 and ("app-only" in (r_app.stderr + r_app.stdout).lower() or "partition" in (r_app.stderr + r_app.stdout).lower())

    # 3. sd_files/scripts/system_diag_hud.js executes real device.getBatteryCharge() & dialog.info()
    seed_sd = tmp_path / "sd_diag"
    (seed_sd / "bruce" / "scripts").mkdir(parents=True, exist_ok=True)
    shutil.copy2(REPO_ROOT / "sd_files" / "scripts" / "system_diag_hud.js", seed_sd / "bruce" / "scripts" / "system_diag_hud.js")

    with start_cardputer(tmp_path / "sess_diag", "native", sd_path=seed_sd) as emu:
        boot_to_main_menu(emu, backend="native")
        emu.serial_send("js run_from_file /bruce/scripts/system_diag_hud.js\n")
        deadline = time.monotonic() + 5.0
        ser = ""
        while time.monotonic() < deadline:
            ser = emu.serial_tail(80)
            if "Battery (%):" in ser and "Free Heap:" in ser:
                break
            time.sleep(0.15)
        assert "Battery (%):" in ser and "Free Heap:" in ser, f"Expected Battery + Free Heap from system_diag_hud.js, got:\n{ser}"
