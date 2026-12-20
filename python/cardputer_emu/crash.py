"""Crash detection & symbolication for Native ASan/UBSan and QEMU Xtensa panics."""

from __future__ import annotations

import re
import signal
import subprocess
from dataclasses import dataclass, field
from pathlib import Path

_BACKTRACE_RE = re.compile(r"Backtrace:\s+((?:0x[0-9a-fA-F]+:0x[0-9a-fA-F]+\s*)+)")
_PC_SP_RE = re.compile(r"(0x[0-9a-fA-F]+):0x[0-9a-fA-F]+")
_GURU_RE = re.compile(r"(Guru Meditation Error:[^\r\n]+)")
_WDT_RE = re.compile(r"(Task watchdog got triggered[^\r\n]+)")
_ASAN_HDR_RE = re.compile(r"ERROR:\s+(AddressSanitizer|UndefinedBehaviorSanitizer):\s*([^\r\n]+)")
_UBSAN_LINE_RE = re.compile(r"([^\r\n]+:\d+:\d+:\s+runtime error:[^\r\n]+)")
_ASAN_FRAME_RE = re.compile(r"^\s*#\d+\s+0x[0-9a-fA-F]+\s+in\s+(.+)$", re.MULTILINE)


@dataclass
class CrashReport:
    kind: str
    summary: str
    frames: list[str] = field(default_factory=list)
    raw_excerpt: str = ""
    exit_code: int | None = None

    def to_dict(self) -> dict:
        return {
            "kind": self.kind,
            "summary": self.summary,
            "frames": list(self.frames),
            "raw_excerpt": self.raw_excerpt,
            "exit_code": self.exit_code,
        }


def find_xtensa_addr2line() -> Path | None:
    candidates = [
        Path.home() / ".platformio/packages/toolchain-xtensa-esp32s3/bin/xtensa-esp32s3-elf-addr2line",
        Path("/var/root/.platformio/packages/toolchain-xtensa-esp32s3/bin/xtensa-esp32s3-elf-addr2line"),
    ]
    for c in candidates:
        if c.exists():
            return c
    return None


def parse_asan_report(stderr_text: str, exit_code: int | None = None) -> CrashReport | None:
    if not stderr_text:
        return None
    m = _ASAN_HDR_RE.search(stderr_text)
    if m:
        tool, detail = m.group(1), m.group(2).strip()
        kind = "asan" if "Address" in tool else "ubsan"
        frames = [f.strip() for f in _ASAN_FRAME_RE.findall(stderr_text)]
        return CrashReport(
            kind=kind,
            summary=f"{tool}: {detail}",
            frames=frames[:20],
            raw_excerpt=stderr_text[-4000:],
            exit_code=exit_code,
        )
    ub = _UBSAN_LINE_RE.search(stderr_text)
    if ub:
        frames = [f.strip() for f in _ASAN_FRAME_RE.findall(stderr_text)]
        if not frames:
            frames = [ub.group(1).strip()]
        return CrashReport(
            kind="ubsan",
            summary=ub.group(1).strip(),
            frames=frames[:20],
            raw_excerpt=stderr_text[-4000:],
            exit_code=exit_code,
        )
    return None


def symbolicate_xtensa_backtrace(
    serial_text: str,
    elf_path: str | Path | None = None,
    exit_code: int | None = None,
) -> CrashReport | None:
    if not serial_text:
        return None
    bt_match = _BACKTRACE_RE.search(serial_text)
    guru_match = _GURU_RE.search(serial_text)
    wdt_match = _WDT_RE.search(serial_text)
    if not bt_match and not guru_match and not wdt_match:
        return None

    kind = "wdt" if (wdt_match and not guru_match) else "esp32_panic"
    if guru_match:
        summary = guru_match.group(1).strip()
    elif wdt_match:
        summary = wdt_match.group(1).strip()
    else:
        summary = "ESP32 Xtensa Backtrace"

    pcs: list[str] = []
    if bt_match:
        pcs = _PC_SP_RE.findall(bt_match.group(1))

    frames = list(pcs)
    if pcs and elf_path is not None:
        elf = Path(elf_path)
        addr2line = find_xtensa_addr2line()
        if elf.exists() and addr2line is not None:
            try:
                proc = subprocess.run(
                    [str(addr2line), "-pfiaC", "-e", str(elf), *pcs],
                    capture_output=True,
                    text=True,
                    timeout=5,
                    check=False,
                )
                if proc.returncode == 0 and proc.stdout.strip():
                    frames = [ln.strip() for ln in proc.stdout.strip().splitlines() if ln.strip()]
            except Exception:
                pass

    return CrashReport(
        kind=kind,
        summary=summary,
        frames=frames[:24],
        raw_excerpt=serial_text[-4000:],
        exit_code=exit_code,
    )


def crash_from_exit_code(exit_code: int, stderr_text: str = "", serial_text: str = "", elf_path: str | Path | None = None) -> CrashReport:
    rep = parse_asan_report(stderr_text, exit_code=exit_code)
    if rep is not None:
        return rep
    rep = symbolicate_xtensa_backtrace(serial_text, elf_path=elf_path, exit_code=exit_code)
    if rep is not None:
        return rep
    if exit_code < 0:
        sig_num = -exit_code
        try:
            sig_name = signal.Signals(sig_num).name
        except ValueError:
            sig_name = f"SIG{sig_num}"
        summary = f"Backend terminated by signal {sig_name} ({exit_code})"
    else:
        summary = f"Backend exited unexpectedly with code {exit_code}"
    excerpt = (stderr_text + "\n" + serial_text).strip()[-4000:]
    return CrashReport(kind="signal", summary=summary, frames=[], raw_excerpt=excerpt, exit_code=exit_code)
