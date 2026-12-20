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
