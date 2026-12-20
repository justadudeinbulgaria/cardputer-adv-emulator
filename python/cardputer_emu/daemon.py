"""Background Unix-socket session daemon (`cardputer-emud`)."""

from __future__ import annotations

import argparse
import base64
import json
import os
import signal
import socket
import struct
import threading
import time
from collections import deque
from pathlib import Path

from cardputer_emu.backends.base import EmulatorBackend
from cardputer_emu.backends.dummy import DummyBackend
from cardputer_emu.crash import CrashReport
from cardputer_emu.keymap import combo_to_events, key_name_to_events, text_to_events
from cardputer_emu.protocol import (
    SessionConfig,
    pid_path_for_session,
    shm_path_for_session,
    socket_path_for_session,
)
from cardputer_emu.shm import (
    CARDPUTER_PROFILE_ADV,
    CARDPUTER_PROFILE_STD,
    CARDPUTER_RADIO_BLE_ADV,
    CARDPUTER_RADIO_BLE_CONN_CFG,
    CARDPUTER_RADIO_WIFI_AP,
    CARDPUTER_RADIO_WIFI_FRAME,
    ShmView,
)


def create_backend(config: SessionConfig, shm: ShmView) -> EmulatorBackend:
    if config.backend == "dummy":
        return DummyBackend(config, shm)
    if config.backend == "native":
        from cardputer_emu.backends.native import NativeBackend

        return NativeBackend(config, shm)
    if config.backend == "qemu":
        from cardputer_emu.backends.qemu import QemuBackend

        return QemuBackend(config, shm)
    raise ValueError(f"Unknown backend {config.backend!r}")


class SessionDaemon:
    def __init__(self, config: SessionConfig):
        self.config = config
        self.session_dir = Path(config.session_dir).expanduser().resolve()
        self.session_dir.mkdir(parents=True, exist_ok=True)
        self.sock_path = socket_path_for_session(self.session_dir)
        self.shm_path = shm_path_for_session(self.session_dir)
        self.pid_path = pid_path_for_session(self.session_dir)

        prof = CARDPUTER_PROFILE_STD if config.profile == "std" else CARDPUTER_PROFILE_ADV
        self.shm = ShmView.open_or_create(self.shm_path, create=True, profile=prof)
        self.backend = create_backend(config, self.shm)

        self._lock = threading.Lock()
        self._serial_buf = ""
        self._serial_lines: deque[str] = deque(maxlen=4000)
        self._serial_seq = 0
        self._serial_chunks: deque[tuple[int, str]] = deque(maxlen=2000)
        self._text_buf = ""
        self._visible_text: deque[str] = deque(maxlen=250)
        self._crash: CrashReport | None = None
        self._start_time = time.monotonic()
        self._running = True
        self._server_sock: socket.socket | None = None

    def _pump_rings(self) -> None:
        ser_bytes = self.shm.drain_serial_tx()
        if ser_bytes:
            chunk = ser_bytes.decode("utf-8", errors="replace")
            self._serial_seq += 1
            self._serial_chunks.append((self._serial_seq, chunk))
            self._serial_buf += chunk
            while "\n" in self._serial_buf:
                ln, _, rest = self._serial_buf.partition("\n")
                self._serial_lines.append(ln.rstrip("\r"))
                self._serial_buf = rest

        txt_bytes = self.shm.drain_text_events()
        if txt_bytes:
            self._text_buf += txt_bytes.decode("utf-8", errors="replace")
            while "\n" in self._text_buf:
                rec, _, rest = self._text_buf.partition("\n")
                self._text_buf = rest
                if rec == "__CLEAR__":
                    self._visible_text.clear()
                else:
                    parts = rec.split("\t", 3)
                    text_val = parts[3] if len(parts) == 4 else rec
                    if text_val:
                        self._visible_text.append(text_val)

        if self._crash is None:
            serial_tail = "\n".join(list(self._serial_lines)[-80:])
            if self._serial_buf:
                serial_tail += "\n" + self._serial_buf
            self._crash = self.backend.poll_crash(serial_tail_text=serial_tail)

    def _serial_tail_list(self, n: int = 100) -> list[str]:
        items = list(self._serial_lines)
        if self._serial_buf:
            items.append(self._serial_buf)
        return items[-n:]

    def _current_visible_text(self) -> list[str]:
        items = list(self._visible_text)
        if not items:
            extra = self.backend.extra_visible_text()
            for e in extra:
                if e not in items:
                    items.append(e)
        return items

    def _crash_response(self) -> dict:
        assert self._crash is not None
        return {
            "ok": False,
            "crashed": True,
            "crash_info": self._crash.to_dict(),
            "serial_tail": self._serial_tail_list(40),
            "visible_text": self._current_visible_text()[-40:],
        }

    def _send_events(self, events: list[tuple[int, bool]], hold_ms: int = 45, gap_ms: int = 25) -> None:
        for raw_code, pressed in events:
            self.shm.push_key_event(raw_code, pressed)
            time.sleep((hold_ms if pressed else gap_ms) / 1000.0)

    def _handle_inject(self, kind: str, payload: dict) -> dict:
        if kind == "battery":
            mv = int(payload.get("mv", 4120))
            self.shm.raw.battery_mv = max(0, min(5000, mv))
            return {"battery_mv": int(self.shm.raw.battery_mv)}
        if kind == "gps":
            nmea = str(payload.get("nmea", "")).strip() + "\r\n"
            written = self.shm.push_gps_rx(nmea.encode("ascii", errors="ignore"))
            return {"bytes_written": written}
        if kind == "wifi-ap":
            ssid = str(payload.get("ssid", "TestAP")).encode("utf-8")[:32]
            bssid_str = str(payload.get("bssid", "11:22:33:44:55:66"))
            bssid = bytes(int(x, 16) for x in bssid_str.split(":")) if ":" in bssid_str else b"\x11\x22\x33\x44\x55\x66"
            ch = int(payload.get("ch", 6)) & 0xFF
            rssi = int(payload.get("rssi", -50))
            auth = int(payload.get("auth", 3)) & 0xFF
            pkt = struct.pack("<6sBbBB", bssid[:6], ch, max(-127, min(0, rssi)), auth, len(ssid)) + ssid
            self.shm.push_radio_packet(CARDPUTER_RADIO_WIFI_AP, pkt)
            return {"injected": "wifi-ap", "ssid": ssid.decode("utf-8", errors="replace")}
        if kind == "wifi-frame":
            raw_hex = str(payload.get("hex", ""))
            frame = bytes.fromhex(raw_hex)
            self.shm.push_radio_packet(CARDPUTER_RADIO_WIFI_FRAME, frame)
            return {"injected": "wifi-frame", "len": len(frame)}
        if kind == "ble-adv":
            mac_str = str(payload.get("mac", "AA:BB:CC:11:22:33"))
            mac = bytes(int(x, 16) for x in mac_str.split(":")) if ":" in mac_str else b"\xAA\xBB\xCC\x11\x22\x33"
            if len(mac) != 6:
                raise ValueError(f"Invalid BLE MAC address: {mac_str!r}")
            rssi = int(payload.get("rssi", -55))
            name = str(payload.get("name", "")).encode("utf-8")[:29]
            mfg = bytes.fromhex(str(payload.get("mfg_hex", ""))) if payload.get("mfg_hex") else b""
            raw_ad = bytes.fromhex(str(payload.get("raw_ad_hex", ""))) if payload.get("raw_ad_hex") else b""
            if len(mfg) > 255 or len(raw_ad) > 255:
                raise ValueError(f"BLE payload exceeds 255 bytes (mfg={len(mfg)}, raw_ad={len(raw_ad)})")
            burst = max(1, int(payload.get("burst", 1)))
            pkt = (
                struct.pack("<6sbBBB", mac[:6], max(-127, min(0, rssi)), len(name), len(mfg), len(raw_ad))
                + name
                + mfg
                + raw_ad
            )
            for _ in range(burst):
                self.shm.push_radio_packet(CARDPUTER_RADIO_BLE_ADV, pkt)
            return {"injected": "ble-adv", "burst": burst}
        if kind == "ble-conn-cfg":
            stall_count = int(payload.get("estalled_count", 0))
            connect_rc = int(payload.get("connect_rc", 0))
            pkt = struct.pack("<ii", connect_rc, stall_count)
            self.shm.push_radio_packet(CARDPUTER_RADIO_BLE_CONN_CFG, pkt)
            return {"injected": "ble-conn-cfg", "estalled_count": stall_count}
        return self.backend.inject(kind, payload)

    def handle_request(self, req: dict) -> dict:
        cmd = req.get("cmd", "")
        with self._lock:
            self._pump_rings()

            if cmd == "status":
                return {
                    "ok": True,
                    "status": "crashed" if self._crash else "running",
                    "backend": self.config.backend,
                    "profile": self.config.profile,
                    "uptime_ms": int((time.monotonic() - self._start_time) * 1000),
                    "free_heap": int(self.shm.raw.free_heap),
                    "crashed": self._crash is not None,
                    "crash_info": self._crash.to_dict() if self._crash else None,
                    "screen_hash": self.shm.frame_hash(),
                }

            if cmd == "stop":
                self._running = False
                return {"ok": True, "status": "stopped"}

            if cmd == "reset":
                self._crash = None
                self._visible_text.clear()
                self._serial_lines.clear()
                self._serial_buf = ""
                self.backend.reset()
                return {"ok": True, "status": "running"}

            if cmd == "serial" and not req.get("send"):
                lines = int(req.get("tail", 100))
                return {
                    "ok": True,
                    "crashed": self._crash is not None,
                    "crash_info": self._crash.to_dict() if self._crash else None,
                    "lines": self._serial_tail_list(lines),
                }

            if cmd == "serial_poll":
                since = int(req.get("since_seq", 0))
                out_parts = [txt for seq, txt in self._serial_chunks if seq > since]
                return {
                    "ok": True,
                    "next_seq": self._serial_seq,
                    "data": "".join(out_parts),
                    "crashed": self._crash is not None,
                }

            if cmd == "diag":
                d = self.backend.diagnostics()
                d["ok"] = self._crash is None
                d["crashed"] = self._crash is not None
                d["crash_info"] = self._crash.to_dict() if self._crash else None
                d["radio_tx_events"] = [
                    {"kind": k, "hex": b.hex()} for k, b in self.shm.drain_radio_tx_packets()
                ]
                return d

            if self._crash is not None:
                return self._crash_response()

            if cmd == "key":
                names = req.get("keys", [])
                hold_ms = int(req.get("hold_ms", 45))
                for name in names:
                    if str(name).lower() == "g0":
                        self.shm.raw.gpio0_pressed = 1
                        time.sleep(hold_ms / 1000.0)
                        self.shm.raw.gpio0_pressed = 0
                        time.sleep(0.025)
                    else:
                        self._send_events(key_name_to_events(str(name)), hold_ms=hold_ms)
                self._pump_rings()
                if self._crash is not None:
                    return self._crash_response()
                return {"ok": True, "screen_hash": self.shm.frame_hash()}

            if cmd == "combo":
                names = [str(x) for x in req.get("keys", [])]
                hold_ms = int(req.get("hold_ms", 45))
                self._send_events(combo_to_events(names), hold_ms=hold_ms)
                self._pump_rings()
                if self._crash is not None:
                    return self._crash_response()
                return {"ok": True, "screen_hash": self.shm.frame_hash()}

            if cmd == "type":
                text = str(req.get("text", ""))
                hold_ms = int(req.get("hold_ms", 35))
                gap_ms = int(req.get("gap_ms", 85))
                self._send_events(text_to_events(text), hold_ms=hold_ms, gap_ms=gap_ms)
                self._pump_rings()
                if self._crash is not None:
                    return self._crash_response()
                return {"ok": True, "screen_hash": self.shm.frame_hash()}

            if cmd == "hold":
                target = str(req.get("target", "g0")).lower()
                ms = int(req.get("ms", 1000))
                if target == "g0":
                    self.shm.raw.gpio0_pressed = 1
                    end = time.monotonic() + (ms / 1000.0)
                    while time.monotonic() < end:
                        time.sleep(min(0.05, max(0.005, end - time.monotonic())))
                        self._pump_rings()
                        if self._crash is not None:
                            self.shm.raw.gpio0_pressed = 0
                            return self._crash_response()
                    self.shm.raw.gpio0_pressed = 0
                else:
                    evs = key_name_to_events(target)
                    self.shm.push_key_event(evs[0][0], True)
                    time.sleep(ms / 1000.0)
                    self.shm.push_key_event(evs[0][0], False)
                self._pump_rings()
                if self._crash is not None:
                    return self._crash_response()
                return {"ok": True, "screen_hash": self.shm.frame_hash()}

            if cmd == "screen":
                want_png = bool(req.get("png", False))
                resp = {
                    "ok": True,
                    "width": int(self.shm.raw.width),
                    "height": int(self.shm.raw.height),
                    "frame_seq": int(self.shm.raw.frame_seq),
                    "backlight": int(self.shm.raw.backlight),
                    "screen_hash": self.shm.frame_hash(),
                    "visible_text": self._current_visible_text(),
                }
                if want_png:
                    resp["png_b64"] = base64.b64encode(self.shm.read_png_bytes()).decode("ascii")
                return resp

            if cmd == "wait_text":
                substr = str(req.get("substring", ""))
                timeout_ms = int(req.get("timeout_ms", 5000))
                case_sensitive = bool(req.get("case_sensitive", False))
                needle = substr if case_sensitive else substr.lower()
                deadline = time.monotonic() + (timeout_ms / 1000.0)
                while True:
                    self._pump_rings()
                    if self._crash is not None:
                        return self._crash_response()
                    vis = self._current_visible_text()
                    hay = vis if case_sensitive else [v.lower() for v in vis]
                    if any(needle in h for h in hay):
                        return {
                            "ok": True,
                            "matched": substr,
                            "visible_text": vis,
                            "screen_hash": self.shm.frame_hash(),
                        }
                    if time.monotonic() >= deadline:
                        return {
                            "ok": False,
                            "timeout": True,
                            "error": f"Timed out after {timeout_ms}ms waiting for text {substr!r}",
                            "visible_text": vis,
                            "serial_tail": self._serial_tail_list(30),
                        }
                    time.sleep(0.025)

            if cmd == "serial":
                send_data = str(req.get("send", ""))
                self.shm.push_serial_rx(send_data.encode("utf-8"))
                time.sleep(0.05)
                self._pump_rings()
                if self._crash is not None:
                    return self._crash_response()
                return {"ok": True, "lines": self._serial_tail_list(int(req.get("tail", 50)))}

            if cmd == "inject":
                kind = str(req.get("kind", ""))
                payload = dict(req.get("payload") or {})
                res = self._handle_inject(kind, payload)
                self._pump_rings()
                return {"ok": True, **res}

            return {"ok": False, "error": f"Unknown command {cmd!r}"}

    def serve_forever(self) -> None:
        if self.sock_path.exists():
            self.sock_path.unlink()
        self.pid_path.write_text(str(os.getpid()), encoding="utf-8")

        self.backend.start()

        srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        srv.bind(str(self.sock_path))
        srv.listen(8)
        srv.settimeout(0.05)
        self._server_sock = srv

        def _sig_handler(_signum, _frame):
            self._running = False

        signal.signal(signal.SIGTERM, _sig_handler)
        signal.signal(signal.SIGINT, _sig_handler)

        try:
            while self._running:
                with self._lock:
                    self._pump_rings()
                try:
                    conn, _ = srv.accept()
                except socket.timeout:
                    continue
                with conn:
                    data = b""
                    while not data.endswith(b"\n"):
                        chunk = conn.recv(65536)
                        if not chunk:
                            break
                        data += chunk
                    if not data:
                        continue
                    try:
                        req = json.loads(data.decode("utf-8"))
                        resp = self.handle_request(req)
                    except Exception as exc:
                        resp = {"ok": False, "error": str(exc)}
                    conn.sendall((json.dumps(resp) + "\n").encode("utf-8"))
        finally:
            srv.close()
            self.backend.stop()
            self.shm.close()
            for p in (self.sock_path, self.shm_path, self.pid_path):
                try:
                    if p.exists():
                        p.unlink()
                except OSError:
                    pass


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Cardputer ADV session daemon")
    ap.add_argument("--config-json", required=True)
    args = ap.parse_args(argv)
    cfg = SessionConfig.from_dict(json.loads(args.config_json))
    daemon = SessionDaemon(cfg)
    daemon.serve_forever()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
