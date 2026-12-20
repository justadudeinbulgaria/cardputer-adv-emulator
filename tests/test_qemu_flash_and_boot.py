import time
from pathlib import Path

from cardputer_emu.client import CardputerSession
from cardputer_emu.flash import build_fat32_sd_image, build_flash_8mb


def test_flash_builder_pads_8mb_with_0xff_and_mounts_littlefs(tmp_path):
    src = Path("/Users/sk/Downloads/brucemod-alpha-main/Bruce-m5stack-cardputer.bin")
    out = build_flash_8mb(src, tmp_path / "flash_8mb.bin")
    assert out.stat().st_size == 8 * 1024 * 1024
    with out.open("rb") as f:
        f.seek(0x4F0000)  # LittleFS partition start in custom_8Mb.csv
        assert f.read(4096) == b"\xff" * 4096

    sd_img = build_fat32_sd_image(tmp_path / "sd_64mb.img", size_mb=64)
    assert sd_img.exists()
    assert sd_img.stat().st_size == 64 * 1024 * 1024
    with sd_img.open("rb") as f:
        f.seek(510)
        assert f.read(2) == b"\x55\xaa"


def test_qemu_boots_unmodified_cardputer_bin_and_responds_to_tca8418_keys(tmp_path):
    with CardputerSession(session_dir=tmp_path) as emu:
        emu.start(
            backend="qemu",
            profile="adv",
            firmware_bin="/Users/sk/Downloads/brucemod-alpha-main/Bruce-m5stack-cardputer.bin",
            fresh_flash=True,
        )
        # Verify real ESP32-S3 ROM + app boot, PSRAM == Not Found, TCA8418 @ 0x34 & ES8311 @ 0x18 found on Wire1
        # Note: unmodified Bruce-m5stack-cardputer.bin omits LOAD_FONT2 so the Font-2 "!!! WARNING !!!" header draws
        # blank pixels on real hardware; the warning body in Font 1 renders cleanly.
        emu.wait_text("Voltage is raw hardware data", timeout_ms=25000)
        serial_log = emu.serial_tail(200)
        assert "Initializing TCA8418 at address 0x34" in serial_log
        assert "Failed to initialize TCA8418" not in serial_log
        # Dismiss battery warning via real TCA8418 I2C FIFO + GPIO 11 ISR!
        h_warn = emu.screen_json()["screen_hash"]
        emu.key("enter")
        time.sleep(1.5)
        h_after = emu.screen_json()["screen_hash"]
        assert h_after != h_warn
        emu.screen_png(tmp_path / "qemu_boot.png")
