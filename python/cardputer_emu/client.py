"""Python client API (`CardputerSession`) for agent & pytest automation."""

from __future__ import annotations

import base64
import json
import os
import signal
import socket
import subprocess
import sys
import time
from pathlib import Path

from cardputer_emu.protocol import (
    SessionConfig,
    default_session_dir,
    pid_path_for_session,
    shm_path_for_session,
    socket_path_for_session,
)


class CardputerEmulatorError(RuntimeError):
    pass


class CardputerCrashError(CardputerEmulatorError):
    def __init__(self, crash_info: dict, response: dict):
        summary = crash_info.get("summary", "Firmware crashed")
        super().__init__(f"[{crash_info.get('kind', 'crash')}] {summary}")
        self.crash_info = crash_info
        self.response = response


class CardputerTimeoutError(CardputerEmulatorError):
    def __init__(self, message: str, response: dict):
        super().__init__(message)
        self.response = response


class CardputerSession:
    def __init__(self, session_dir: str | Path | None = None):
        self.session_dir = Path(session_dir) if session_dir is not None else default_session_dir()
        self.session_dir = self.session_dir.expanduser().resolve()
        self.sock_path = socket_path_for_session(self.session_dir)
        self._owns_daemon = False

    def __enter__(self) -> "CardputerSession":
        return self

    def __exit__(self, exc_type, exc, tb) -> None:
        if self._owns_daemon:
            try:
                self.stop()
            except Exception:
                pass

    def _cleanup_stale_session(self) -> None:
        pid_file = pid_path_for_session(self.session_dir)
        if self.sock_path.exists():
            try:
                resp = self._rpc({"cmd": "stop"}, timeout=2.0, raise_on_error=False)
                if resp.get("ok"):
                    deadline = time.monotonic() + 2.0
                    while time.monotonic() < deadline and self.sock_path.exists():
                        time.sleep(0.02)
            except Exception:
                pass

        if pid_file.exists():
            try:
                old_pid = int(pid_file.read_text(encoding="utf-8").strip())
                os.kill(old_pid, signal.SIGTERM)
                time.sleep(0.1)
            except Exception:
                pass

        for p in (self.sock_path, shm_path_for_session(self.session_dir), pid_file):
            try:
                if p.exists():
                    p.unlink()
            except OSError:
                pass

    def start(
        self,
        backend: str = "native",
        profile: str = "adv",
        firmware_bin: str | Path | None = None,
        elf_path: str | Path | None = None,
        sd_path: str | Path | None = None,
        no_sd: bool = False,
        fresh_flash: bool = False,
        heap_limit: int = 327680,
        startup_timeout_s: float = 15.0,
    ) -> dict:
        self.session_dir.mkdir(parents=True, exist_ok=True)
        self._cleanup_stale_session()

        cfg = SessionConfig(
            session_dir=str(self.session_dir),
            backend=backend,
            profile=profile,
            firmware_bin=str(Path(firmware_bin).resolve()) if firmware_bin else None,
            elf_path=str(Path(elf_path).resolve()) if elf_path else None,
            sd_path=str(Path(sd_path).resolve()) if sd_path else None,
            no_sd=no_sd,
            fresh_flash=fresh_flash,
            heap_limit=heap_limit,
        )

        log_path = self.session_dir / "daemon.log"
        env = os.environ.copy()
        py_root = str(Path(__file__).resolve().parents[1])
        env["PYTHONPATH"] = py_root + (os.pathsep + env["PYTHONPATH"] if env.get("PYTHONPATH") else "")

        with log_path.open("w", encoding="utf-8") as log_f:
            proc = subprocess.Popen(
                [sys.executable, "-m", "cardputer_emu.daemon", "--config-json", json.dumps(cfg.to_dict())],
                stdout=log_f,
                stderr=subprocess.STDOUT,
                start_new_session=True,
                env=env,
            )

        self._owns_daemon = True
        deadline = time.monotonic() + startup_timeout_s
        while time.monotonic() < deadline:
            if proc.poll() is not None:
                log_txt = log_path.read_text(encoding="utf-8", errors="replace")
                raise CardputerEmulatorError(f"cardputer-emud failed to start (rc={proc.returncode}):\n{log_txt}")
            if self.sock_path.exists():
                try:
                    return self.status()
                except Exception:
                    pass
            time.sleep(0.03)

        log_txt = log_path.read_text(encoding="utf-8", errors="replace") if log_path.exists() else ""
        raise CardputerEmulatorError(f"Timed out waiting for cardputer-emud socket:\n{log_txt}")

    def _rpc(self, payload: dict, timeout: float = 30.0, raise_on_error: bool = True) -> dict:
        if not self.sock_path.exists():
            raise CardputerEmulatorError(f"No active emulator session at {self.session_dir} (missing {self.sock_path})")
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
            s.settimeout(timeout)
            s.connect(str(self.sock_path))
            s.sendall((json.dumps(payload) + "\n").encode("utf-8"))
            buf = b""
            while not buf.endswith(b"\n"):
                chunk = s.recv(65536)
                if not chunk:
                    break
                buf += chunk
        resp = json.loads(buf.decode("utf-8"))
        if raise_on_error and not resp.get("ok", False):
            if resp.get("crashed"):
                raise CardputerCrashError(resp.get("crash_info") or {}, resp)
            if resp.get("timeout"):
                raise CardputerTimeoutError(resp.get("error", "Timeout"), resp)
            raise CardputerEmulatorError(resp.get("error", f"Command failed: {resp}"))
        return resp

    def status(self) -> dict:
        return self._rpc({"cmd": "status"})

    def stop(self) -> dict:
        if not self.sock_path.exists():
            self._owns_daemon = False
            return {"ok": True, "status": "stopped"}
        resp = self._rpc({"cmd": "stop"}, raise_on_error=False)
        deadline = time.monotonic() + 3.0
        while time.monotonic() < deadline and self.sock_path.exists():
            time.sleep(0.02)
        self._owns_daemon = False
        return resp

    def reset(self) -> dict:
        return self._rpc({"cmd": "reset"})

    def key(self, *names: str, hold_ms: int = 45) -> dict:
        return self._rpc({"cmd": "key", "keys": list(names), "hold_ms": hold_ms})

    def combo(self, *names: str, hold_ms: int = 45) -> dict:
        return self._rpc({"cmd": "combo", "keys": list(names), "hold_ms": hold_ms})

    def type_text(self, text: str, hold_ms: int = 35) -> dict:
        return self._rpc({"cmd": "type", "text": text, "hold_ms": hold_ms})

    def hold(self, target: str = "g0", ms: int = 1000) -> dict:
        return self._rpc({"cmd": "hold", "target": target, "ms": ms}, timeout=max(30.0, ms / 1000.0 + 10.0))

    def screen_png(self, out_path: str | Path | None = None) -> bytes:
        resp = self._rpc({"cmd": "screen", "png": True})
        png_bytes = base64.b64decode(resp["png_b64"])
        if out_path is not None:
            p = Path(out_path)
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(png_bytes)
        return png_bytes

    def screen_json(self) -> dict:
        return self._rpc({"cmd": "screen", "png": False})

    def wait_text(self, substring: str, timeout_ms: int = 5000, case_sensitive: bool = False) -> dict:
        return self._rpc(
            {"cmd": "wait_text", "substring": substring, "timeout_ms": timeout_ms, "case_sensitive": case_sensitive},
            timeout=max(30.0, timeout_ms / 1000.0 + 10.0),
        )

    def serial_tail(self, lines: int = 100) -> str:
        resp = self._rpc({"cmd": "serial", "tail": lines}, raise_on_error=False)
        return "\n".join(resp.get("lines") or [])

    def serial_send(self, data: str) -> dict:
        return self._rpc({"cmd": "serial", "send": data})

    def diag(self) -> dict:
        return self._rpc({"cmd": "diag"}, raise_on_error=False)

    def inject(self, inject_kind: str, /, **kwargs) -> dict:
        return self._rpc({"cmd": "inject", "kind": inject_kind, "payload": kwargs})
