"""Task 4 Tests: Local `cardputer-emu ui` HTTP + RFC 6455 WebSocket server."""

from __future__ import annotations

import base64
import http.client
import json
import os
import socket
import struct
import time
from pathlib import Path

from conftest import REPO_ROOT
from cardputer_emu.web_server import WebWorkbenchServer


def _ws_connect(host: str, port: int, path: str = "/ws", origin: str | None = None) -> tuple[socket.socket, int]:
    sock = socket.create_connection((host, port), timeout=5.0)
    key = base64.b64encode(os.urandom(16)).decode("ascii")
    headers = [
        f"GET {path} HTTP/1.1",
        f"Host: {host}:{port}",
        "Upgrade: websocket",
        "Connection: Upgrade",
        f"Sec-WebSocket-Key: {key}",
        "Sec-WebSocket-Version: 13",
    ]
    if origin is not None:
        headers.append(f"Origin: {origin}")
    req = "\r\n".join(headers) + "\r\n\r\n"
    sock.sendall(req.encode("ascii"))

    resp = b""
    while b"\r\n\r\n" not in resp:
        chunk = sock.recv(4096)
        if not chunk:
            break
        resp += chunk
    status_line = resp.split(b"\r\n", 1)[0].decode("latin1")
    code = int(status_line.split()[1])
    return sock, code


def _ws_send_text(sock: socket.socket, text: str) -> None:
    payload = text.encode("utf-8")
    mask = os.urandom(4)
    header = bytearray([0x81])
    n = len(payload)
    if n < 126:
        header.append(0x80 | n)
    elif n < 65536:
        header.append(0x80 | 126)
        header.extend(struct.pack(">H", n))
    else:
        header.append(0x80 | 127)
        header.extend(struct.pack(">Q", n))
    header.extend(mask)
    masked = bytes(b ^ mask[i & 3] for i, b in enumerate(payload))
    sock.sendall(bytes(header) + masked)


def _ws_recv_frame(sock: socket.socket, timeout: float = 5.0) -> tuple[int, bytes]:
    sock.settimeout(timeout)

    def recvn(k: int) -> bytes:
        buf = bytearray()
        while len(buf) < k:
            c = sock.recv(k - len(buf))
            if not c:
                raise EOFError("WebSocket closed")
            buf.extend(c)
        return bytes(buf)

    b0, b1 = recvn(2)
    opcode = b0 & 0x0F
    masked = (b1 & 0x80) != 0
    length = b1 & 0x7F
    if length == 126:
        length = struct.unpack(">H", recvn(2))[0]
    elif length == 127:
        length = struct.unpack(">Q", recvn(8))[0]
    mask_key = recvn(4) if masked else b""
    data = recvn(length)
    if masked:
        data = bytes(b ^ mask_key[i & 3] for i, b in enumerate(data))
    return opcode, data


def test_web_server_serves_coop_coep_and_blocks_cross_origin_csrf(tmp_path):
    with WebWorkbenchServer(
        session_dir=tmp_path / "ui_sess",
        backend="dummy",
        host="127.0.0.1",
        port=0,
    ) as srv:
        conn = http.client.HTTPConnection("127.0.0.1", srv.port, timeout=5.0)
        conn.request("GET", "/")
        res = conn.getresponse()
        body = res.read().decode("utf-8")
        assert res.status == 200
        assert "Cardputer ADV Emulator Workbench" in body
        assert res.getheader("Cross-Origin-Opener-Policy") == "same-origin"
        assert res.getheader("Cross-Origin-Embedder-Policy") == "require-corp"

        # Status endpoint works for allowed GitHub Pages origin
        conn.request("GET", "/api/status", headers={"Origin": "https://justadudeinbulgaria.github.io"})
        res_ok = conn.getresponse()
        st = json.loads(res_ok.read().decode("utf-8"))
        assert res_ok.status == 200
        assert st["localDaemon"] is True
        assert st["backend"] == "dummy"

        # Evil cross-origin POST to /api/load-firmware MUST be rejected with 403
        conn.request(
            "POST",
            "/api/load-firmware?name=evil.bin",
            body=b"\xe9\x00\x02\x3f" + b"\x00" * 64,
            headers={"Origin": "https://evil.example"},
        )
        res_csrf = conn.getresponse()
        res_csrf.read()
        assert res_csrf.status == 403

        # Evil cross-origin WebSocket upgrade MUST be rejected with 403
        ws_evil, ws_code = _ws_connect("127.0.0.1", srv.port, "/ws", origin="https://evil.example")
        ws_evil.close()
        assert ws_code == 403
        conn.close()


def test_websocket_streams_rgb565_frames_keys_and_serial_on_native(tmp_path):
    with WebWorkbenchServer(
        session_dir=tmp_path / "ui_native",
        backend="native",
        fresh_flash=True,
        host="127.0.0.1",
        port=0,
    ) as srv:
        ws, code = _ws_connect("127.0.0.1", srv.port, "/ws", origin=f"http://127.0.0.1:{srv.port}")
        assert code == 101
        try:
            got_frame = False
            deadline = time.monotonic() + 10.0
            while time.monotonic() < deadline and not got_frame:
                opcode, payload = _ws_recv_frame(ws, timeout=3.0)
                if opcode == 0x02 and len(payload) == 1 + 8 + 240 * 135 * 2:
                    assert payload[0] == 0x01
                    seq = struct.unpack("<Q", payload[1:9])[0]
                    # Ensure non-black pixels rendered
                    non_zero = any(b != 0 for b in payload[9:])
                    if seq > 0 and non_zero:
                        got_frame = True
            assert got_frame, "Expected non-black 64,809-byte RGB565 binary frame over WebSocket"

            # Dismiss first-boot warning + "New SD set up" via raw TCA8418 Enter (67) so loop() SerialCli starts
            for _ in range(3):
                _ws_send_text(ws, json.dumps({"type": "key", "raw": 67, "pressed": True}))
                time.sleep(0.06)
                _ws_send_text(ws, json.dumps({"type": "key", "raw": 67, "pressed": False}))
                time.sleep(0.55)

            _ws_send_text(ws, json.dumps({"type": "serial_rx", "data": "sd info\n"}))
            serial_acc = ""
            deadline2 = time.monotonic() + 8.0
            while time.monotonic() < deadline2 and "SD Status:" not in serial_acc:
                opcode, payload = _ws_recv_frame(ws, timeout=2.0)
                if opcode == 0x01:
                    msg = json.loads(payload.decode("utf-8"))
                    if msg.get("type") == "serial_tx":
                        serial_acc += msg.get("data", "")
            assert "SD Status:" in serial_acc, f"Expected 'SD Status:' over WS serial_tx, got {serial_acc!r}"
        finally:
            ws.close()


def test_web_server_blocks_host_dns_rebinding_and_cli_accepts_firmware_sd_img_aliases(tmp_path):
    """Regression test for Final Review Issues #9 and #12:
    1. Requests without Origin but with untrusted Host header (DNS rebinding) or Sec-Fetch-Site: cross-site return 403.
    2. CLI accepts --firmware and --sd-img aliases on `ui`/`start` and rejects unknown flags on non-inject commands.
    """
    import pytest
    from cardputer_emu import cli

    with WebWorkbenchServer(
        session_dir=tmp_path / "ui_rebind",
        backend="dummy",
        host="127.0.0.1",
        port=0,
    ) as srv:
        conn = http.client.HTTPConnection("127.0.0.1", srv.port, timeout=5.0)
        conn.putrequest("GET", "/api/status", skip_host=True)
        conn.putheader("Host", f"evil.rebind.example:{srv.port}")
        conn.endheaders()
        res_rebind = conn.getresponse()
        res_rebind.read()
        assert res_rebind.status == 403, f"Expected 403 for DNS-rebinding Host header, got {res_rebind.status}"

        conn.request("GET", "/api/status", headers={"Sec-Fetch-Site": "cross-site"})
        res_sfs = conn.getresponse()
        res_sfs.read()
        assert res_sfs.status == 403, f"Expected 403 for Sec-Fetch-Site: cross-site without whitelisted Origin"
        conn.close()

    # CLI must reject unknown flags on `ui` (rather than silently swallowing via parse_known_args)
    with pytest.raises(SystemExit):
        cli.main(["--session-dir", str(tmp_path / "cli_bad"), "ui", "--unknown-bogus-flag"])

    # CLI must accept `--firmware` and `--sd-img` aliases on `start`
    sd_img = tmp_path / "cli_alias_sd.img"
    rc = cli.main(
        [
            "--session-dir",
            str(tmp_path / "cli_ok"),
            "start",
            "--backend",
            "dummy",
            "--firmware",
            str(REPO_ROOT / "Bruce-m5stack-cardputer.bin"),
            "--sd-img",
            str(sd_img),
        ]
    )
    assert rc == 0
    cli.main(["--session-dir", str(tmp_path / "cli_ok"), "stop"])


def test_local_ui_boots_app_only_and_qio_trap_bins_and_mounts_qemu_sd_files(tmp_path):
    """Regression test for Final Review Issues #1 and #8:
    1. Isolated app-only 0x10000 .bin (with no sibling bootloader.bin) boots to non-black ST7789 pixels via /api/load-firmware.
    2. QIO-at-0x0 (byte[2]==0x00) merged .bin is auto-patched to 0x02 DIO by build_flash_8mb and boots in QEMU.
    3. POST /api/sd-file on qemu backend updates QEMU's mounted FAT32 SD volume.
    """
    merged = bytearray((REPO_ROOT / "Bruce-m5stack-cardputer.bin").read_bytes())
    app_only_slice = bytes(merged[0x10000:])
    qio_trapped = bytearray(merged)
    qio_trapped[2] = 0x00  # Would cause ESP32-S3 ROM ets_loader.c 78 boot loop if unpatched!

    with WebWorkbenchServer(
        session_dir=tmp_path / "ui_qemu_bins",
        backend="dummy",
        host="127.0.0.1",
        port=0,
    ) as srv:
        for label, payload in [("app_only.bin", app_only_slice), ("qio_trapped.bin", bytes(qio_trapped))]:
            conn = http.client.HTTPConnection("127.0.0.1", srv.port, timeout=35.0)
            conn.request(
                "POST",
                f"/api/load-firmware?name={label}",
                body=payload,
                headers={"Origin": f"http://127.0.0.1:{srv.port}", "Content-Type": "application/octet-stream"},
            )
            res = conn.getresponse()
            data = json.loads(res.read().decode("utf-8"))
            conn.close()
            assert res.status == 200 and data["ok"] is True, f"Failed loading {label}: {data}"

            ws, code = _ws_connect("127.0.0.1", srv.port, "/ws", origin=f"http://127.0.0.1:{srv.port}")
            assert code == 101
            try:
                got_pixels = False
                deadline = time.monotonic() + 25.0
                while time.monotonic() < deadline and not got_pixels:
                    opcode, pkt = _ws_recv_frame(ws, timeout=5.0)
                    if opcode == 0x02 and len(pkt) == 64809 and any(b != 0 for b in pkt[9:]):
                        got_pixels = True
                assert got_pixels, f"{label} did not render non-black ST7789 pixels in local QEMU!"
            finally:
                ws.close()

        # POST /api/sd-file on live qemu backend must rebuild & attach FAT32 SD image containing the file
        conn = http.client.HTTPConnection("127.0.0.1", srv.port, timeout=35.0)
        note_payload = b"HELLO_FROM_QEMU_WEB_SD_FILE\n"
        conn.request(
            "POST",
            "/api/sd-file?path=/bruce/notes/web_drop.txt",
            body=note_payload,
            headers={"Origin": f"http://127.0.0.1:{srv.port}", "Content-Type": "application/octet-stream"},
        )
        res_sd = conn.getresponse()
        sd_data = json.loads(res_sd.read().decode("utf-8"))
        conn.close()
        assert res_sd.status == 200 and sd_data["ok"] is True
        assert srv.sd_path is not None and Path(srv.sd_path).is_file()
        assert note_payload in Path(srv.sd_path).read_bytes(), "Expected dropped SD file inside QEMU's active FAT32 .img!"


def test_hot_load_custom_firmware_bin_switches_to_qemu_and_boots(tmp_path):
    prod_bin = (REPO_ROOT / "Bruce-m5stack-cardputer.bin").read_bytes()
    with WebWorkbenchServer(
        session_dir=tmp_path / "ui_hotload",
        backend="dummy",
        host="127.0.0.1",
        port=0,
    ) as srv:
        conn = http.client.HTTPConnection("127.0.0.1", srv.port, timeout=25.0)
        conn.request(
            "POST",
            "/api/load-firmware?name=Bruce-m5stack-cardputer.bin",
            body=prod_bin,
            headers={
                "Origin": f"http://127.0.0.1:{srv.port}",
                "Content-Type": "application/octet-stream",
            },
        )
        res = conn.getresponse()
        data = json.loads(res.read().decode("utf-8"))
        assert res.status == 200, data
        assert data["ok"] is True
        assert data["backend"] == "qemu"
        conn.close()

        ws, code = _ws_connect("127.0.0.1", srv.port, "/ws", origin=f"http://127.0.0.1:{srv.port}")
        assert code == 101
        try:
            got_non_black = False
            deadline = time.monotonic() + 25.0
            while time.monotonic() < deadline and not got_non_black:
                opcode, payload = _ws_recv_frame(ws, timeout=5.0)
                if opcode == 0x02 and len(payload) == 64809 and payload[0] == 0x01:
                    if any(b != 0 for b in payload[9:]):
                        got_non_black = True
            assert got_non_black, "Expected QEMU hot-loaded .bin to render non-black ST7789 pixels over WS"
        finally:
            ws.close()
