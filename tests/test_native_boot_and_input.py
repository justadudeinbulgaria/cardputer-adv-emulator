import time

from cardputer_emu.client import CardputerSession


def test_native_cardputer_adv_boots_initializes_sd_and_navigates_menu(tmp_path):
    with CardputerSession(session_dir=tmp_path) as emu:
        emu.start(backend="native", profile="adv", fresh_flash=True)
        # Dismiss first-boot battery warning ("Press ANY KEY to continue.")
        emu.wait_text("WARNING", timeout_ms=8000)
        emu.key("enter")
        # Wait for first-run New SD dialog ("New SD set up:") and dismiss it
        emu.wait_text("New SD set up", timeout_ms=10000)
        emu.key("enter")

        # Now on main menu!
        time.sleep(0.3)
        screen = emu.screen_json()
        assert screen["width"] == 240 and screen["height"] == 135
        png = emu.screen_png(tmp_path / "main_menu.png")
        assert len(png) > 200

        # Navigate right via Cardputer ADV TCA8418 key ('/')
        h1 = emu.screen_json()["screen_hash"]
        emu.key("/")
        time.sleep(0.3)
        h2 = emu.screen_json()["screen_hash"]
        assert h1 != h2

        serial_out = emu.serial_tail(200)
        assert "Initializing TCA8418 at address 0x34" in serial_out
        assert "Failed to initialize TCA8418" not in serial_out
