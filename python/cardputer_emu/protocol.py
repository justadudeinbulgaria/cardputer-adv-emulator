"""Session configuration & Unix domain socket helpers."""

from __future__ import annotations

import hashlib
from dataclasses import asdict, dataclass
from pathlib import Path


@dataclass
class SessionConfig:
    session_dir: str
    backend: str = "native"
    profile: str = "adv"
    firmware_bin: str | None = None
    elf_path: str | None = None
    sd_path: str | None = None
    no_sd: bool = False
    fresh_flash: bool = False
    heap_limit: int = 327680

    def to_dict(self) -> dict:
        return asdict(self)

    @classmethod
    def from_dict(cls, d: dict) -> "SessionConfig":
        valid = {k: v for k, v in d.items() if k in cls.__dataclass_fields__}
        return cls(**valid)


def default_session_dir() -> Path:
    return Path("/tmp/cardputer-emu-default")


def socket_path_for_session(session_dir: str | Path) -> Path:
    """Short /tmp AF_UNIX path (<104 bytes on macOS) keyed by resolved session_dir."""
    resolved = str(Path(session_dir).expanduser().resolve())
    digest = hashlib.sha1(resolved.encode("utf-8")).hexdigest()[:16]
    return Path(f"/tmp/cpemu-{digest}.sock")


def shm_path_for_session(session_dir: str | Path) -> Path:
    return Path(session_dir).expanduser().resolve() / "cardputer.shm"


def pid_path_for_session(session_dir: str | Path) -> Path:
    return Path(session_dir).expanduser().resolve() / "daemon.pid"
