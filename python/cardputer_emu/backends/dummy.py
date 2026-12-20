"""Deterministic subprocess dummy backend for testing daemon, CLI, and crash recovery."""

from __future__ import annotations

import os
import signal
import subprocess
import sys
import threading
import time
from pathlib import Path

from cardputer_emu.backends.base import EmulatorBackend
from cardputer_emu.crash import CrashReport, crash_from_exit_code
from cardputer_emu.shm import CARDPUTER_FB_PIXELS, ShmView

_WORKER_CODE = r'''
import os, signal, sys, time
from cardputer_emu.shm import ShmView, CARDPUTER_FB_PIXELS

shm_path = sys.argv[1]
crash_flag_path = sys.argv[2]
shm = ShmView.open_or_create(shm_path, create=False)
shm.raw.free_heap = 280000
shm.raw.min_free_heap = 265000

# Paint a deterministic header gradient so PNG output is non-empty
for i in range(240 * 20):
    shm.raw.fb_rgb565[i] = 0x07E0
shm.raw.frame_seq += 1

rx_buf = bytearray()
while True:
    if os.path.exists(crash_flag_path):
        kind = open(crash_flag_path, "r").read().strip()
        try:
            os.unlink(crash_flag_path)
        except OSError:
            pass
        if kind == "asan":
            try:
                import resource
                resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
            except Exception:
                pass
            sys.stderr.write(
                "=================================================================\n"
                "==99999==ERROR: AddressSanitizer: heap-buffer-overflow on address 0x602000000010\n"
                "    #0 0x1000abcd in dummyCrashFunc src/foo.cpp:42\n"
                "    #1 0x1000ef01 in loop src/main.cpp:630\n"
            )
            sys.stderr.flush()
            os.kill(os.getpid(), signal.SIGABRT)
        sys.exit(1)

    ev = shm.pop_key_event()
    if ev is not None:
        raw_code, pressed = ev
        if pressed:
            msg = f"0\t10\t20\tDUMMY_KEY_{raw_code}\n".encode("utf-8")
            ShmView._ring_write(shm.raw.text_ring, msg)
            color = (raw_code * 997) & 0xFFFF
            for i in range(240 * 20, min(CARDPUTER_FB_PIXELS, 240 * 40)):
                shm.raw.fb_rgb565[i] = color
            shm.raw.frame_seq += 1

    ser_in = ShmView._ring_read(shm.raw.serial_rx_ring, 1024)
    if ser_in:
        rx_buf.extend(ser_in)
        while b"\n" in rx_buf:
            line, _, rest = rx_buf.partition(b"\n")
            rx_buf = bytearray(rest)
            reply = b"PONG:" + line.strip() + b"\n"
            ShmView._ring_write(shm.raw.serial_tx_ring, reply)

    time.sleep(0.01)
'''


class DummyBackend(EmulatorBackend):
    def __init__(self, config, shm: ShmView):
        super().__init__(config, shm)
        self._proc: subprocess.Popen | None = None
        self._stderr_chunks: list[str] = []
        self._stderr_thread: threading.Thread | None = None
        self._crash_report: CrashReport | None = None
        self._stopping = False
        self._crash_flag = Path(self.config.session_dir) / "dummy_crash.trigger"

    def start(self) -> None:
        self._stopping = False
        self._crash_report = None
        self._stderr_chunks.clear()
        if self._crash_flag.exists():
            self._crash_flag.unlink()
        env = os.environ.copy()
        py_root = str(Path(__file__).resolve().parents[2])
        env["PYTHONPATH"] = py_root + (os.pathsep + env["PYTHONPATH"] if env.get("PYTHONPATH") else "")
        self._proc = subprocess.Popen(
            [sys.executable, "-c", _WORKER_CODE, str(self.shm.path), str(self._crash_flag)],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE,
            text=True,
            env=env,
        )
        self._stderr_thread = threading.Thread(target=self._read_stderr, daemon=True)
        self._stderr_thread.start()
        # Wait briefly for initial frame_seq > 0
        deadline = time.monotonic() + 2.0
        while time.monotonic() < deadline and int(self.shm.raw.frame_seq) == 0:
            if self._proc.poll() is not None:
                break
            time.sleep(0.01)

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

    def inject(self, kind: str, payload: dict) -> dict:
        if kind == "dummy-crash":
            crash_kind = payload.get("kind", "asan")
            self._crash_flag.write_text(str(crash_kind), encoding="utf-8")
            # Wait up to 5s for child process to exit so crash is latched deterministically
            deadline = time.monotonic() + 5.0
            while time.monotonic() < deadline and self.is_alive():
                time.sleep(0.01)
            return {"triggered": crash_kind}
        return super().inject(kind, payload)
