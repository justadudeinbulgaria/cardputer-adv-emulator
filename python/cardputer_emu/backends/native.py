"""Lifted Native macOS ASan/UBSan backend (`brucemod-cardputer-native`)."""

from __future__ import annotations

import os
import shutil
import subprocess
import threading
import time
from pathlib import Path

from cardputer_emu.backends.base import EmulatorBackend
from cardputer_emu.crash import CrashReport, crash_from_exit_code
from cardputer_emu.shm import ShmView


def default_native_binary() -> Path:
    emu_root = Path(__file__).resolve().parents[3]
    return emu_root / "build" / "native" / "brucemod-cardputer-native"


class NativeBackend(EmulatorBackend):
    def __init__(self, config, shm: ShmView):
        super().__init__(config, shm)
        self._proc: subprocess.Popen | None = None
        self._stderr_chunks: list[str] = []
        self._stderr_thread: threading.Thread | None = None
        self._crash_report: CrashReport | None = None
        self._stopping = False
        self.session_dir = Path(self.config.session_dir)
        self.lfs_dir = self.session_dir / "native_lfs"
        self.sd_dir = Path(self.config.sd_path) if self.config.sd_path else (self.session_dir / "native_sd")

    def start(self) -> None:
        exe = Path(self.config.firmware_bin) if self.config.firmware_bin else default_native_binary()
        if not exe.exists():
            raise FileNotFoundError(
                f"Native Cardputer binary not found at {exe}. Build target `brucemod-cardputer-native` first."
            )

        if self.config.fresh_flash:
            if self.lfs_dir.exists():
                shutil.rmtree(self.lfs_dir)
            if not self.config.sd_path and self.sd_dir.exists():
                shutil.rmtree(self.sd_dir)

        self.lfs_dir.mkdir(parents=True, exist_ok=True)
        cmd = [
            str(exe),
            "--shm",
            str(self.shm.path),
            "--lfs-dir",
            str(self.lfs_dir),
            "--profile",
            self.config.profile,
            "--heap-limit",
            str(self.config.heap_limit),
        ]
        if self.config.no_sd:
            cmd.append("--no-sd")
        else:
            self.sd_dir.mkdir(parents=True, exist_ok=True)
            cmd.extend(["--sd-dir", str(self.sd_dir)])

        self._stopping = False
        self._crash_report = None
        self._stderr_chunks.clear()

        env = os.environ.copy()
        env["ASAN_OPTIONS"] = env.get("ASAN_OPTIONS", "detect_leaks=0:abort_on_error=1:symbolize=1")
        env["UBSAN_OPTIONS"] = env.get("UBSAN_OPTIONS", "print_stacktrace=1:halt_on_error=1")

        self._proc = subprocess.Popen(
            cmd,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE,
            text=True,
            env=env,
        )
        self._stderr_thread = threading.Thread(target=self._read_stderr, daemon=True)
        self._stderr_thread.start()

        deadline = time.monotonic() + 5.0
        while time.monotonic() < deadline and int(self.shm.raw.frame_seq) == 0:
            if self._proc.poll() is not None:
                break
            time.sleep(0.02)

    def _read_stderr(self) -> None:
        assert self._proc is not None and self._proc.stderr is not None
        for line in self._proc.stderr:
            self._stderr_chunks.append(line)

    def stop(self) -> None:
        self._stopping = True
        if self._proc is not None and self._proc.poll() is None:
            self._proc.terminate()
            try:
                self._proc.wait(timeout=2.0)
            except subprocess.TimeoutExpired:
                self._proc.kill()
                self._proc.wait(timeout=1.0)
        if self._stderr_thread is not None:
            self._stderr_thread.join(timeout=0.5)
        self._proc = None

    def is_alive(self) -> bool:
        return self._proc is not None and self._proc.poll() is None

    def poll_crash(self, serial_tail_text: str = "") -> CrashReport | None:
        if self._crash_report is not None:
            return self._crash_report
        if self._stopping or self._proc is None:
            return None
        rc = self._proc.poll()
        if rc is None:
            return None
        if self._stderr_thread is not None:
            self._stderr_thread.join(timeout=0.5)
        stderr_text = "".join(self._stderr_chunks)
        self._crash_report = crash_from_exit_code(rc, stderr_text=stderr_text, serial_text=serial_tail_text)
        return self._crash_report

    def diagnostics(self) -> dict:
        d = super().diagnostics()
        d["lfs_dir"] = str(self.lfs_dir)
        d["sd_dir"] = None if self.config.no_sd else str(self.sd_dir)
        return d
