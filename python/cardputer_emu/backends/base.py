"""Abstract base class for Cardputer emulator backends."""

from __future__ import annotations

from abc import ABC, abstractmethod

from cardputer_emu.crash import CrashReport
from cardputer_emu.protocol import SessionConfig
from cardputer_emu.shm import ShmView


class EmulatorBackend(ABC):
    def __init__(self, config: SessionConfig, shm: ShmView):
        self.config = config
        self.shm = shm

    @abstractmethod
    def start(self) -> None:
        ...

    @abstractmethod
    def stop(self) -> None:
        ...

    def reset(self) -> None:
        self.stop()
        self.start()

    @abstractmethod
    def is_alive(self) -> bool:
        ...

    @abstractmethod
    def poll_crash(self, serial_tail_text: str = "") -> CrashReport | None:
        ...

    def diagnostics(self) -> dict:
        flags = int(self.shm.raw.flags) if self.shm.raw is not None else 0
        return {
            "backend": self.config.backend,
            "profile": self.config.profile,
            "free_heap": int(self.shm.raw.free_heap),
            "min_free_heap": int(self.shm.raw.min_free_heap),
            "battery_mv": int(self.shm.raw.battery_mv),
            "backlight": int(self.shm.raw.backlight),
            "sd_mounted": bool(flags & 0x01),
            "es8311_speaker_on": bool(flags & 0x02),
            "es8311_mic_on": bool(flags & 0x04),
            "tca8418_irq_low": bool(flags & 0x08),
            "rgb_led_color": int(self.shm.raw.rgb_led_color),
            "ir_tx_count": int(self.shm.raw.ir_tx_count),
        }

    def extra_visible_text(self) -> list[str]:
        return []

    def inject(self, kind: str, payload: dict) -> dict:
        raise ValueError(f"Unsupported inject kind {kind!r} for backend {self.config.backend!r}")
