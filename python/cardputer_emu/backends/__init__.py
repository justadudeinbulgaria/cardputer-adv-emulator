"""Emulator backend implementations (dummy, native, qemu)."""

from cardputer_emu.backends.base import EmulatorBackend
from cardputer_emu.backends.dummy import DummyBackend

__all__ = ["EmulatorBackend", "DummyBackend"]
