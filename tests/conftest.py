"""Shared pytest fixtures and UI navigation helpers for dual-tier Cardputer ADV firmware tests."""

from __future__ import annotations

import os
import re
import time
from pathlib import Path

from cardputer_emu.client import CardputerSession

EMU_ROOT = Path(__file__).resolve().parents[1]


def _resolve_firmware_root() -> Path:
    env_dir = os.environ.get("BRUCEMOD_FIRMWARE_DIR")
    if env_dir:
        return Path(env_dir).expanduser().resolve()
    for name in ("brucemod-alpha-main", "brucemod-cardputer-adv"):
        cand = EMU_ROOT.parent / name
        if cand.exists():
            return cand.resolve()
    return (EMU_ROOT.parent / "brucemod-cardputer-adv").resolve()


REPO_ROOT = _resolve_firmware_root()
QEMU_BRIDGE_BIN = (
    EMU_ROOT / "build" / "qemu-fw" / "Bruce-m5stack-cardputer-qemu.bin"
    if (EMU_ROOT / "build" / "qemu-fw" / "Bruce-m5stack-cardputer-qemu.bin").exists()
    else REPO_ROOT / "Bruce-m5stack-cardputer-qemu.bin"
)
QEMU_BRIDGE_ELF = (
    EMU_ROOT / "build" / "qemu-fw" / "firmware.elf"
    if (EMU_ROOT / "build" / "qemu-fw" / "firmware.elf").exists()
    else REPO_ROOT / ".pio" / "build" / "m5stack-cardputer-qemu" / "firmware.elf"
)

_CLOCK_RE = re.compile(r"^\d{2}:\d{2}:\d{2}$")
_VOLT_RE = re.compile(r"^\d+\.\d+V$")
_PCT_RE = re.compile(r"^\d+%$")


def _selected_label(vis: list[str]) -> str:
    """Return the currently highlighted item label from visible_text."""
    prompt_lines = [v.strip() for v in vis if v.strip().startswith(">") and v.strip() != "> Back"]
    if prompt_lines:
        return prompt_lines[-1].lstrip(">").strip()
    for v in reversed(vis):
        s = v.strip()
        if not s:
            continue
        if _CLOCK_RE.match(s) or _VOLT_RE.match(s) or _PCT_RE.match(s) or s in ("SD", "READY."):
            continue
        return s
    return ""


def start_cardputer(
    session_dir: Path,
    backend: str,
    *,
    profile: str = "adv",
    sd_path: str | Path | None = None,
    no_sd: bool = False,
    fresh_flash: bool = True,
    firmware_bin: str | Path | None = None,
    elf_path: str | Path | None = None,
) -> CardputerSession:
    emu = CardputerSession(session_dir=session_dir)
    if backend == "qemu":
        fw = str(firmware_bin) if firmware_bin else str(QEMU_BRIDGE_BIN)
        elf = str(elf_path) if elf_path else str(QEMU_BRIDGE_ELF)
    else:
        fw = str(firmware_bin) if firmware_bin else None
        elf = str(elf_path) if elf_path else None
    emu.start(
        backend=backend,
        profile=profile,
        firmware_bin=fw,
        elf_path=elf,
        sd_path=str(sd_path) if sd_path else None,
        no_sd=no_sd,
        fresh_flash=fresh_flash,
    )
    return emu


def boot_to_main_menu(emu: CardputerSession, *, backend: str, expect_warning: bool = True, expect_new_sd: bool = True) -> None:
    timeout = 40000 if backend == "qemu" else 10000
    if expect_warning:
        emu.wait_text("Press ANY KEY", timeout_ms=timeout)
        emu.key("enter")
        time.sleep(0.5 if backend == "native" else 1.2)

    # Dismiss "New SD set up" modal if present, or wait through "No SD card detected"
    deadline = time.monotonic() + (25.0 if backend == "qemu" else 12.0)
    while time.monotonic() < deadline:
        vis = " ".join(emu.screen_json().get("visible_text", []))
        if "New SD set up" in vis:
            emu.key("enter")
            time.sleep(0.45 if backend == "native" else 0.9)
            continue
        if any(tok in vis for tok in ("Quick", "WiFi", "BLE", "Files", "Config", "Others")):
            return
        time.sleep(0.2)
    raise AssertionError(f"Did not reach Main Menu; visible_text={emu.screen_json().get('visible_text')}")


def step_to_menu_item(
    emu: CardputerSession,
    target: str,
    *,
    backend: str,
    step_key: str = ".",
    max_steps: int = 36,
    match_any: bool = False,
    exact: bool = False,
) -> None:
    """Step through Main Menu or submenu until `target` is the selected item."""
    delay = 0.28 if backend == "native" else 0.45
    needle = target.lower()
    for _ in range(max_steps):
        vis = emu.screen_json().get("visible_text", [])
        matched = False
        if match_any:
            matched = any((v.strip().lower() == needle if exact else needle in v.lower()) for v in vis)
        else:
            sel = _selected_label(vis).lower()
            matched = (sel == needle) if exact else (needle in sel)
        if matched:
            # Confirm stability across a short window to avoid matching mid-frame icon strip draws
            time.sleep(0.08)
            vis2 = emu.screen_json().get("visible_text", [])
            if match_any:
                if any((v.strip().lower() == needle if exact else needle in v.lower()) for v in vis2):
                    return
            else:
                sel2 = _selected_label(vis2).lower()
                if (sel2 == needle) if exact else (needle in sel2):
                    return
        emu.key(step_key)
        time.sleep(delay)
    raise AssertionError(
        f"Could not navigate to menu item {target!r}; selected={_selected_label(emu.screen_json().get('visible_text', []))!r}, "
        f"visible={emu.screen_json().get('visible_text')}"
    )
