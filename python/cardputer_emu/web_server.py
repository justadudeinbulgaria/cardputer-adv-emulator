"""Local `cardputer-emu ui` stdlib HTTP + RFC 6455 WebSocket Workbench Server."""

from __future__ import annotations

import base64
import ctypes
import hashlib
import json
import mimetypes
import os
import posixpath
import socket
import struct
import threading
import time
import urllib.parse
import webbrowser
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from cardputer_emu.client import CardputerSession
from cardputer_emu.protocol import default_session_dir, shm_path_for_session
from cardputer_emu.shm import (
    CARDPUTER_FB_PIXELS,
    CARDPUTER_FLAG_ES8311_MIC_ON,
    CARDPUTER_FLAG_ES8311_SPKR_ON,
    CARDPUTER_FLAG_SD_MOUNTED,
    ShmView,
)

_WS_GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
_ALLOWED_HTTPS_ORIGINS = frozenset({"https://justadudeinbulgaria.github.io"})


def _emu_root() -> Path:
    return Path(__file__).resolve().parents[2]


def _is_allowed_origin(origin: str | None) -> bool:
    if not origin:
        return True
    o = origin.strip().lower().rstrip("/")
    if o in _ALLOWED_HTTPS_ORIGINS:
        return True
    parsed = urllib.parse.urlparse(o)
    if parsed.scheme in ("http", "https") and parsed.hostname in ("127.0.0.1", "localhost", "[::1]", "::1"):
        return True
    return False


def _ws_encode_frame(opcode: int, payload: bytes) -> bytes:
    n = len(payload)
    out = bytearray([0x80 | (opcode & 0x0F)])
    if n < 126:
        out.append(n)
    elif n < 65536:
        out.append(126)
        out.extend(struct.pack(">H", n))
    else:
        out.append(127)
        out.extend(struct.pack(">Q", n))
    out.extend(payload)
    return bytes(out)


def _ws_read_client_frame(sock: socket.socket) -> tuple[int, bytes] | None:
    def recvn(k: int) -> bytes | None:
        buf = bytearray()
        while len(buf) < k:
            try:
                chunk = sock.recv(k - len(buf))
            except socket.timeout:
                if len(buf) == 0:
                    return None
                continue
            except OSError:
                return b""
            if not chunk:
                return b""
            buf.extend(chunk)
        return bytes(buf)

    hdr = recvn(2)
    if hdr is None:
        return None
    if len(hdr) < 2:
        return (0x08, b"")
    b0, b1 = hdr[0], hdr[1]
    opcode = b0 & 0x0F
    masked = (b1 & 0x80) != 0
    length = b1 & 0x7F
    if length == 126:
        ext = recvn(2)
        if not ext or len(ext) < 2:
            return (0x08, b"")
        length = struct.unpack(">H", ext)[0]
    elif length == 127:
        ext = recvn(8)
        if not ext or len(ext) < 8:
            return (0x08, b"")
        length = struct.unpack(">Q", ext)[0]
    if length > 16 * 1024 * 1024:
        return (0x08, b"")
    mask_key = b""
    if masked:
        mk = recvn(4)
        if not mk or len(mk) < 4:
            return (0x08, b"")
        mask_key = mk
    data = recvn(length) if length > 0 else b""
    if data is None or len(data) < length:
        return (0x08, b"")
    if masked:
        data = bytes(b ^ mask_key[i & 3] for i, b in enumerate(data))
    return (opcode, data)


class WebWorkbenchServer:
    def __init__(
        self,
        *,
        session_dir: str | Path | None = None,
        backend: str = "qemu",
        profile: str = "adv",
        firmware_bin: str | Path | None = None,
        elf_path: str | Path | None = None,
        sd_path: str | Path | None = None,
        no_sd: bool = False,
        fresh_flash: bool = False,
        host: str = "127.0.0.1",
        port: int = 8765,
        attach_existing: bool = False,
    ):
        self.session_dir = Path(session_dir) if session_dir else default_session_dir()
        self.session_dir = self.session_dir.expanduser().resolve()
        self.web_dir = _emu_root() / "web"
        self.host = host
        self.requested_port = port
        self.port = port

        self.backend = backend
        self.profile = profile
        self.firmware_bin = str(firmware_bin) if firmware_bin else None
        self.elf_path = str(elf_path) if elf_path else None
        self.sd_path = str(sd_path) if sd_path else None
        self.no_sd = no_sd
        self.fresh_flash = fresh_flash
        self.attach_existing = attach_existing

        self._session_lock = threading.RLock()
        self.session = CardputerSession(session_dir=self.session_dir)
        self.shm: ShmView | None = None
        self._httpd: ThreadingHTTPServer | None = None
        self._serve_thread: threading.Thread | None = None
        self._running = False
        self._uploads_dir = self.session_dir / "web_uploads"

    def __enter__(self) -> "WebWorkbenchServer":
        self.start()
        return self

    def __exit__(self, exc_type, exc, tb) -> None:
        self.stop()

    def _open_shm(self) -> None:
        if self.shm is not None:
            try:
                self.shm.close()
            except Exception:
                pass
            self.shm = None
        shm_file = shm_path_for_session(self.session_dir)
        if shm_file.exists():
            self.shm = ShmView.open_or_create(shm_file, create=False)

    def _ensure_session_started(self) -> None:
        with self._session_lock:
            explicit_override = bool(self.firmware_bin or self.sd_path or self.fresh_flash or self.no_sd)
            if self.attach_existing and not explicit_override and self.session.sock_path.exists():
                try:
                    st = self.session.status()
                    self.backend = st.get("backend", self.backend)
                    self._open_shm()
                    return
                except Exception:
                    pass
            startup_timeout = 30.0 if self.backend == "qemu" else 15.0
            self.session.start(
                backend=self.backend,
                profile=self.profile,
                firmware_bin=self.firmware_bin,
                elf_path=self.elf_path,
                sd_path=self.sd_path,
                no_sd=self.no_sd,
                fresh_flash=self.fresh_flash,
                startup_timeout_s=startup_timeout,
            )
            self._open_shm()

    def reload_firmware(self, fw_bytes: bytes, filename: str = "uploaded.bin") -> dict:
        with self._session_lock:
            self._uploads_dir.mkdir(parents=True, exist_ok=True)
            safe_name = Path(filename).name or "uploaded.bin"
            dst = self._uploads_dir / safe_name
            dst.write_bytes(fw_bytes)
            self.backend = "qemu"
            self.firmware_bin = str(dst)
            self.elf_path = None
            self.fresh_flash = True
            if self.shm is not None:
                try:
                    self.shm.close()
                except Exception:
                    pass
                self.shm = None
            st = self.session.start(
                backend="qemu",
                profile=self.profile,
                firmware_bin=self.firmware_bin,
                sd_path=self.sd_path,
                no_sd=self.no_sd,
                fresh_flash=True,
                startup_timeout_s=30.0,
            )
            self._open_shm()
            return {"ok": True, "backend": "qemu", "firmware": safe_name, "status": st}

    def reload_sd_image(self, sd_bytes: bytes, filename: str = "uploaded_sd.img") -> dict:
        with self._session_lock:
            self._uploads_dir.mkdir(parents=True, exist_ok=True)
            safe_name = Path(filename).name or "uploaded_sd.img"
            dst = self._uploads_dir / safe_name
            # QEMU's sd_realize requires power-of-2 SD card image size (>= 1 MiB)
            pow2 = 1024 * 1024
            while pow2 < len(sd_bytes):
                pow2 *= 2
            dst.write_bytes(sd_bytes if pow2 == len(sd_bytes) else (sd_bytes + b"\x00" * (pow2 - len(sd_bytes))))
            self.sd_path = str(dst)
            self.no_sd = False
            if self.shm is not None:
                try:
                    self.shm.close()
                except Exception:
                    pass
                self.shm = None
            st = self.session.start(
                backend=self.backend,
                profile=self.profile,
                firmware_bin=self.firmware_bin,
                elf_path=self.elf_path,
                sd_path=self.sd_path,
                no_sd=False,
                fresh_flash=False,
                startup_timeout_s=30.0 if self.backend == "qemu" else 15.0,
            )
            self._open_shm()
            return {"ok": True, "backend": self.backend, "sd_image": safe_name, "status": st}

    def write_sd_file(self, rel_path: str, payload: bytes) -> dict:
        clean = posixpath.normpath("/" + rel_path.lstrip("/")).lstrip("/")
        if not clean or clean.startswith(".."):
            raise ValueError("Invalid SD relative path")
        with self._session_lock:
            sd_dir = Path(self.sd_path) if (self.sd_path and Path(self.sd_path).is_dir()) else (self.session_dir / "native_sd")
            sd_root = sd_dir.resolve()
            target = (sd_root / clean).resolve()
            if not target.is_relative_to(sd_root):
                raise ValueError("SD path escapes SD root")
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(payload)

            if self.backend == "qemu":
                from cardputer_emu.flash import build_fat32_sd_image

                staged_img = self.session_dir / "web_staged_sd_64mb.img"
                build_fat32_sd_image(staged_img, size_mb=64, seed_dir=sd_root)
                self.sd_path = str(staged_img)
                self.no_sd = False
                if self.shm is not None:
                    try:
                        self.shm.close()
                    except Exception:
                        pass
                    self.shm = None
                self.session.start(
                    backend="qemu",
                    profile=self.profile,
                    firmware_bin=self.firmware_bin,
                    elf_path=self.elf_path,
                    sd_path=self.sd_path,
                    no_sd=False,
                    fresh_flash=False,
                    startup_timeout_s=30.0,
                )
                self._open_shm()
            return {"ok": True, "path": "/" + clean, "bytes": len(payload)}

    def read_frame_packet(self) -> tuple[int, bytes] | None:
        with self._session_lock:
            if self.shm is None:
                return None
            seq = int(self.shm.raw.frame_seq)
            fb_bytes = ctypes.string_at(ctypes.addressof(self.shm.raw.fb_rgb565), CARDPUTER_FB_PIXELS * 2)
            pkt = b"\x01" + struct.pack("<Q", seq) + fb_bytes
            return seq, pkt

    def read_telemetry(self) -> dict:
        with self._session_lock:
            if self.shm is None:
                return {"driver": f"local-{self.backend}"}
            raw = self.shm.raw
            flags = int(raw.flags)
            return {
                "type": "telemetry",
                "driver": f"local-{self.backend}",
                "backend": self.backend,
                "frame_seq": int(raw.frame_seq),
                "free_heap": int(raw.free_heap),
                "min_free_heap": int(raw.min_free_heap),
                "battery_mv": int(raw.battery_mv),
                "rgb_led": int(raw.rgb_led_color),
                "sd_mounted": bool(flags & CARDPUTER_FLAG_SD_MOUNTED),
                "speaker_on": bool(flags & CARDPUTER_FLAG_ES8311_SPKR_ON),
                "mic_on": bool(flags & CARDPUTER_FLAG_ES8311_MIC_ON),
            }

    def start(self) -> None:
        self._ensure_session_started()
        outer = self

        class Handler(BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def log_message(self, fmt, *args):
                return

            def _add_isolation_and_cors_headers(self) -> None:
                self.send_header("Cross-Origin-Opener-Policy", "same-origin")
                self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
                self.send_header("Cross-Origin-Resource-Policy", "cross-origin")
                origin = self.headers.get("Origin")
                if origin and _is_allowed_origin(origin):
                    self.send_header("Access-Control-Allow-Origin", origin)
                    self.send_header("Access-Control-Allow-Methods", "GET, POST, OPTIONS")
                    self.send_header("Access-Control-Allow-Headers", "Content-Type")

            def _check_origin(self) -> bool:
                # 1. Host header validation against DNS-rebinding attacks
                host_hdr = (self.headers.get("Host") or "").strip()
                if host_hdr:
                    parsed_host = urllib.parse.urlparse(f"http://{host_hdr}").hostname or ""
                    allowed_hosts = {"127.0.0.1", "localhost", "::1", outer.host}
                    if parsed_host not in allowed_hosts:
                        body = json.dumps({"ok": False, "error": "Forbidden Host"}).encode("utf-8")
                        self.send_response(HTTPStatus.FORBIDDEN)
                        self.send_header("Content-Type", "application/json")
                        self.send_header("Content-Length", str(len(body)))
                        self.end_headers()
                        self.wfile.write(body)
                        return False

                origin = self.headers.get("Origin")
                sec_fetch_site = (self.headers.get("Sec-Fetch-Site") or "").strip().lower()
                # 2. Reject cross-site browser requests that stripped Origin
                if sec_fetch_site == "cross-site" and not origin:
                    body = json.dumps({"ok": False, "error": "Forbidden cross-site request"}).encode("utf-8")
                    self.send_response(HTTPStatus.FORBIDDEN)
                    self.send_header("Content-Type", "application/json")
                    self.send_header("Content-Length", str(len(body)))
                    self.end_headers()
                    self.wfile.write(body)
                    return False

                if not _is_allowed_origin(origin):
                    body = json.dumps({"ok": False, "error": "Forbidden Origin"}).encode("utf-8")
                    self.send_response(HTTPStatus.FORBIDDEN)
                    self.send_header("Content-Type", "application/json")
                    self.send_header("Content-Length", str(len(body)))
                    self.end_headers()
                    self.wfile.write(body)
                    return False
                return True

            def _send_json(self, status: int, obj: dict) -> None:
                body = json.dumps(obj).encode("utf-8")
                self.send_response(status)
                self._add_isolation_and_cors_headers()
                self.send_header("Content-Type", "application/json; charset=utf-8")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def do_OPTIONS(self) -> None:
                if not self._check_origin():
                    return
                self.send_response(HTTPStatus.NO_CONTENT)
                self._add_isolation_and_cors_headers()
                self.send_header("Content-Length", "0")
                self.end_headers()

            def do_GET(self) -> None:
                if not self._check_origin():
                    return
                parsed = urllib.parse.urlparse(self.path)
                route = parsed.path

                if route == "/ws" and self.headers.get("Upgrade", "").lower() == "websocket":
                    self._handle_websocket()
                    return

                if route == "/api/status":
                    self._send_json(
                        200,
                        {
                            "ok": True,
                            "localDaemon": True,
                            "backend": outer.backend,
                            "profile": outer.profile,
                            "firmware": outer.firmware_bin,
                        },
                    )
                    return

                # Serve static files from web/
                rel = route.lstrip("/") or "index.html"
                safe_rel = posixpath.normpath(rel)
                if safe_rel.startswith(".."):
                    self._send_json(403, {"ok": False, "error": "Invalid path"})
                    return
                fpath = (outer.web_dir / safe_rel).resolve()
                if not fpath.is_relative_to(outer.web_dir.resolve()) or not fpath.is_file():
                    # Also allow serving default Bruce-m5stack-cardputer.bin fallback if web/dist copy isn't created yet
                    if safe_rel == "dist/Bruce-m5stack-cardputer.bin":
                        from cardputer_emu.backends.qemu import repo_root

                        cand = repo_root() / "Bruce-m5stack-cardputer.bin"
                        if cand.is_file():
                            fpath = cand
                        else:
                            self._send_json(404, {"ok": False, "error": "Not found"})
                            return
                    else:
                        self._send_json(404, {"ok": False, "error": "Not found"})
                        return

                data = fpath.read_bytes()
                ctype, _ = mimetypes.guess_type(str(fpath))
                if fpath.suffix == ".wasm":
                    ctype = "application/wasm"
                elif fpath.suffix in (".js", ".mjs"):
                    ctype = "text/javascript; charset=utf-8"
                elif fpath.suffix == ".css":
                    ctype = "text/css; charset=utf-8"
                elif not ctype:
                    ctype = "application/octet-stream"

                self.send_response(200)
                self._add_isolation_and_cors_headers()
                self.send_header("Cache-Control", "no-cache")
                self.send_header("Content-Type", ctype)
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)

            def do_POST(self) -> None:
                if not self._check_origin():
                    return
                parsed = urllib.parse.urlparse(self.path)
                qs = urllib.parse.parse_qs(parsed.query)
                length = int(self.headers.get("Content-Length", "0"))
                if length <= 0 or length > 64 * 1024 * 1024:
                    self._send_json(400, {"ok": False, "error": "Invalid payload size"})
                    return
                body = self.rfile.read(length)

                try:
                    if parsed.path == "/api/load-firmware":
                        name = (qs.get("name") or ["uploaded.bin"])[0]
                        res = outer.reload_firmware(body, name)
                        self._send_json(200, res)
                        return
                    if parsed.path == "/api/load-sd":
                        name = (qs.get("name") or ["uploaded_sd.img"])[0]
                        res = outer.reload_sd_image(body, name)
                        self._send_json(200, res)
                        return
                    if parsed.path == "/api/sd-file":
                        rel_path = (qs.get("path") or ["/bruce/notes/upload.txt"])[0]
                        res = outer.write_sd_file(rel_path, body)
                        self._send_json(200, res)
                        return
                    self._send_json(404, {"ok": False, "error": "Unknown endpoint"})
                except ValueError as exc:
                    self._send_json(400, {"ok": False, "error": str(exc)})
                except Exception as exc:
                    self._send_json(500, {"ok": False, "error": str(exc)})

            def _handle_websocket(self) -> None:
                ws_key = self.headers.get("Sec-WebSocket-Key", "").strip()
                if not ws_key:
                    self._send_json(400, {"ok": False, "error": "Missing Sec-WebSocket-Key"})
                    return
                accept = base64.b64encode(
                    hashlib.sha1((ws_key + _WS_GUID).encode("ascii")).digest()
                ).decode("ascii")
                self.send_response(HTTPStatus.SWITCHING_PROTOCOLS)
                self.send_header("Upgrade", "websocket")
                self.send_header("Connection", "Upgrade")
                self.send_header("Sec-WebSocket-Accept", accept)
                self.end_headers()
                self.wfile.flush()

                sock = self.connection
                sock.settimeout(0.05)
                send_lock = threading.Lock()
                ws_alive = True

                def ws_send(opcode: int, payload: bytes) -> bool:
                    nonlocal ws_alive
                    if not ws_alive:
                        return False
                    frame = _ws_encode_frame(opcode, payload)
                    with send_lock:
                        try:
                            sock.sendall(frame)
                            return True
                        except OSError:
                            ws_alive = False
                            return False

                def push_loop() -> None:
                    nonlocal ws_alive
                    last_seq = -1
                    serial_seq = 0
                    last_tele = 0.0
                    # Sync initial serial sequence tail
                    try:
                        poll0 = outer.session._rpc({"cmd": "serial_poll", "since_seq": 0}, timeout=1.5, raise_on_error=False)
                        if poll0.get("ok"):
                            serial_seq = int(poll0.get("next_seq", 0))
                            init_data = poll0.get("data", "")
                            if init_data:
                                ws_send(0x01, json.dumps({"type": "serial_tx", "data": init_data[-8192:]}).encode("utf-8"))
                    except Exception:
                        pass

                    while ws_alive and outer._running:
                        fp = outer.read_frame_packet()
                        if fp is not None:
                            seq, pkt = fp
                            if seq != last_seq:
                                last_seq = seq
                                if not ws_send(0x02, pkt):
                                    break
                        now = time.monotonic()
                        if now - last_tele >= 0.25:
                            last_tele = now
                            tele = outer.read_telemetry()
                            if not ws_send(0x01, json.dumps(tele).encode("utf-8")):
                                break
                            try:
                                sp = outer.session._rpc(
                                    {"cmd": "serial_poll", "since_seq": serial_seq},
                                    timeout=1.0,
                                    raise_on_error=False,
                                )
                                if sp.get("ok"):
                                    serial_seq = int(sp.get("next_seq", serial_seq))
                                    sdata = sp.get("data", "")
                                    if sdata:
                                        if not ws_send(0x01, json.dumps({"type": "serial_tx", "data": sdata}).encode("utf-8")):
                                            break
                            except Exception:
                                pass
                        time.sleep(0.025)

                pusher = threading.Thread(target=push_loop, daemon=True)
                pusher.start()

                try:
                    while ws_alive and outer._running:
                        item = _ws_read_client_frame(sock)
                        if item is None:
                            continue
                        opcode, payload = item
                        if opcode == 0x08:
                            ws_alive = False
                            break
                        if opcode == 0x09:
                            ws_send(0x0A, payload)
                            continue
                        if opcode == 0x01:
                            try:
                                msg = json.loads(payload.decode("utf-8"))
                            except Exception:
                                continue
                            mtype = msg.get("type")
                            with outer._session_lock:
                                if mtype == "key" and outer.shm is not None:
                                    outer.shm.push_key_event(int(msg["raw"]) & 0xFF, bool(msg.get("pressed")))
                                elif mtype == "g0" and outer.shm is not None:
                                    outer.shm.raw.gpio0_pressed = 1 if msg.get("pressed") else 0
                                elif mtype == "serial_rx":
                                    s = str(msg.get("data", ""))
                                    if outer.shm is not None:
                                        outer.shm.push_serial_rx(s.encode("utf-8"))
                                elif mtype == "inject":
                                    kind = str(msg.get("kind", ""))
                                    pl = dict(msg.get("payload") or {})
                                    outer.session._rpc(
                                        {"cmd": "inject", "kind": kind, "payload": pl},
                                        timeout=2.0,
                                        raise_on_error=False,
                                    )
                                elif mtype == "reset":
                                    outer.session._rpc({"cmd": "reset"}, timeout=5.0, raise_on_error=False)
                finally:
                    ws_alive = False
                    pusher.join(timeout=0.5)
                    self.close_connection = True

        self._httpd = ThreadingHTTPServer((self.host, self.requested_port), Handler)
        self._httpd.daemon_threads = True
        self.port = self._httpd.server_address[1]
        self._running = True
        self._serve_thread = threading.Thread(target=self._httpd.serve_forever, daemon=True)
        self._serve_thread.start()

    def stop(self) -> None:
        self._running = False
        if self._httpd is not None:
            self._httpd.shutdown()
            self._httpd.server_close()
            self._httpd = None
        if self._serve_thread is not None:
            self._serve_thread.join(timeout=1.5)
            self._serve_thread = None
        if self.shm is not None:
            try:
                self.shm.close()
            except Exception:
                pass
            self.shm = None
        if self.session._owns_daemon:
            try:
                self.session.stop()
            except Exception:
                pass


def run_ui_command(
    *,
    session_dir: Path,
    backend: str = "qemu",
    profile: str = "adv",
    firmware_bin: str | None = None,
    elf_path: str | None = None,
    sd_path: str | None = None,
    no_sd: bool = False,
    fresh_flash: bool = False,
    host: str = "127.0.0.1",
    port: int = 8765,
    open_browser: bool = True,
    attach_existing: bool = True,
) -> int:
    srv = WebWorkbenchServer(
        session_dir=session_dir,
        backend=backend,
        profile=profile,
        firmware_bin=firmware_bin,
        elf_path=elf_path,
        sd_path=sd_path,
        no_sd=no_sd,
        fresh_flash=fresh_flash,
        host=host,
        port=port,
        attach_existing=attach_existing,
    )
    srv.start()
    url = f"http://{host}:{srv.port}/"
    print(f"Cardputer ADV Workbench UI running at {url} (backend={srv.backend})")
    if open_browser:
        try:
            webbrowser.open(url)
        except Exception:
            pass
    try:
        while True:
            time.sleep(0.5)
    except KeyboardInterrupt:
        pass
    finally:
        srv.stop()
    return 0
