"""Task 5 Browser Verification: Client-Side 60 FPS `brucemod.wasm` Quick Browser Preview.

Serves `web/` over a plain static HTTP server (NO local `/api/status` daemon — simulating
static GitHub Pages!) and drives headless Chrome (127.0.0.1:9222) via Chrome DevTools Protocol
to verify:
1. `brucemod.wasm` boots client-side in a Web Worker without SharedArrayBuffer and renders
   non-black 240x135 pixels to `#tft-canvas` (`frameSeq > 0`).
2. Dismissing boot prompts & sending `sd info` in the Web Serial CLI returns `SD Status: Mounted`
   from inside `brucemod.wasm`!
3. Dropping a `.bmp` image renders pixels onto `#tft-canvas`, and dropping an ESP32-S3 `.bin`
   firmware file in Quick Browser Preview Mode triggers the `.bin` guardrail banner
   (`btn-guardrail-switch-hw`) instead of pretending to execute `.bin` in `brucemod.wasm`.
"""

from __future__ import annotations

import base64
import functools
import json
import mimetypes
import os
import socket
import struct
import threading
import time
import urllib.parse
import urllib.request
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

EMU_ROOT = Path(__file__).resolve().parents[1]
WEB_DIR = EMU_ROOT / "web"


class _CdpClient:
    """Minimal stdlib Chrome DevTools Protocol WebSocket client."""

    def __init__(self, ws_url: str):
        parsed = urllib.parse.urlparse(ws_url)
        host = parsed.hostname or "127.0.0.1"
        port = parsed.port or 9222
        path = parsed.path + (f"?{parsed.query}" if parsed.query else "")
        self.sock = socket.create_connection((host, port), timeout=10.0)
        key = base64.b64encode(os.urandom(16)).decode("ascii")
        req = (
            f"GET {path} HTTP/1.1\r\n"
            f"Host: {host}:{port}\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            f"Sec-WebSocket-Key: {key}\r\n"
            "Sec-WebSocket-Version: 13\r\n\r\n"
        )
        self.sock.sendall(req.encode("ascii"))
        resp = b""
        while b"\r\n\r\n" not in resp:
            c = self.sock.recv(4096)
            if not c:
                raise RuntimeError("CDP handshake closed early")
            resp += c
        status = int(resp.split(b"\r\n", 1)[0].split()[1])
        if status != 101:
            raise RuntimeError(f"CDP WebSocket failed with HTTP {status}")
        self._msg_id = 0

    def close(self) -> None:
        try:
            self.sock.close()
        except Exception:
            pass

    def _send_ws(self, text: str) -> None:
        payload = text.encode("utf-8")
        mask = os.urandom(4)
        hdr = bytearray([0x81])
        n = len(payload)
        if n < 126:
            hdr.append(0x80 | n)
        elif n < 65536:
            hdr.append(0x80 | 126)
            hdr.extend(struct.pack(">H", n))
        else:
            hdr.append(0x80 | 127)
            hdr.extend(struct.pack(">Q", n))
        hdr.extend(mask)
        masked = bytes(b ^ mask[i & 3] for i, b in enumerate(payload))
        self.sock.sendall(bytes(hdr) + masked)

    def _recv_ws(self, timeout: float = 10.0) -> str:
        self.sock.settimeout(timeout)

        def recvn(k: int) -> bytes:
            buf = bytearray()
            while len(buf) < k:
                c = self.sock.recv(k - len(buf))
                if not c:
                    raise EOFError("CDP socket closed")
                buf.extend(c)
            return bytes(buf)

        while True:
            b0, b1 = recvn(2)
            opcode = b0 & 0x0F
            masked = (b1 & 0x80) != 0
            length = b1 & 0x7F
            if length == 126:
                length = struct.unpack(">H", recvn(2))[0]
            elif length == 127:
                length = struct.unpack(">Q", recvn(8))[0]
            mk = recvn(4) if masked else b""
            data = recvn(length)
            if masked:
                data = bytes(b ^ mk[i & 3] for i, b in enumerate(data))
            if opcode == 0x09:
                # Ping -> Pong
                pong = bytearray([0x8A, 0x80 | len(data)]) + os.urandom(4)
                self.sock.sendall(bytes(pong))
                continue
            if opcode == 0x01:
                return data.decode("utf-8", errors="replace")

    def call(self, method: str, params: dict | None = None, timeout: float = 15.0) -> dict:
        self._msg_id += 1
        mid = self._msg_id
        self._send_ws(json.dumps({"id": mid, "method": method, "params": params or {}}))
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            raw = self._recv_ws(timeout=max(0.5, deadline - time.monotonic()))
            msg = json.loads(raw)
            if msg.get("id") == mid:
                if "error" in msg:
                    raise RuntimeError(f"CDP {method} error: {msg['error']}")
                return msg.get("result", {})
        raise TimeoutError(f"CDP {method} timed out")

    def eval_js(self, expr: str, await_promise: bool = True, timeout: float = 15.0):
        res = self.call(
            "Runtime.evaluate",
            {
                "expression": expr,
                "returnByValue": True,
                "awaitPromise": await_promise,
            },
            timeout=timeout,
        )
        if "exceptionDetails" in res:
            raise RuntimeError(f"JS exception: {res['exceptionDetails']}")
        return res.get("result", {}).get("value")


def _start_static_web_server():
    class StaticHandler(SimpleHTTPRequestHandler):
        def log_message(self, fmt, *args):
            return

        def guess_type(self, path):
            if str(path).endswith(".wasm"):
                return "application/wasm"
            if str(path).endswith(".js") or str(path).endswith(".mjs"):
                return "text/javascript"
            return super().guess_type(path)

    handler = functools.partial(StaticHandler, directory=str(WEB_DIR))
    httpd = ThreadingHTTPServer(("127.0.0.1", 0), handler)
    t = threading.Thread(target=httpd.serve_forever, daemon=True)
    t.start()
    return httpd, httpd.server_address[1]


def _open_cdp_tab(url: str) -> tuple[_CdpClient, str]:
    req = urllib.request.Request(
        f"http://127.0.0.1:9222/json/new?{urllib.parse.quote(url, safe=':/?=&')}",
        method="PUT",
    )
    with urllib.request.urlopen(req, timeout=5.0) as resp:
        info = json.loads(resp.read().decode("utf-8"))
    cdp = _CdpClient(info["webSocketDebuggerUrl"])
    cdp.call("Runtime.enable")
    cdp.call("Page.enable")
    return cdp, info["id"]


def _close_cdp_tab(tab_id: str) -> None:
    try:
        urllib.request.urlopen(f"http://127.0.0.1:9222/json/close/{tab_id}", timeout=3.0).read()
    except Exception:
        pass


def test_wasm_preview_boots_in_browser_runs_serial_cli_and_enforces_bin_guardrail():
    wasm_file = WEB_DIR / "dist" / "brucemod.wasm"
    assert wasm_file.is_file(), f"Missing built WASM preview binary: {wasm_file}"
    assert wasm_file.stat().st_size < 25 * 1024 * 1024

    httpd, port = _start_static_web_server()
    cdp, tab_id = _open_cdp_tab(f"http://127.0.0.1:{port}/index.html?mode=preview")
    try:
        # 1. Wait for brucemod.wasm Web Worker to boot and render non-black frames to #tft-canvas
        deadline = time.monotonic() + 20.0
        booted = False
        last_state = None
        while time.monotonic() < deadline:
            last_state = cdp.eval_js(
                """(() => {
                    const app = window.cardputerWorkbench;
                    if (!app) return null;
                    const px = app.chassis.lastRgb565;
                    let nonZero = 0;
                    for (let i = 0; i < px.length; i++) if (px[i] !== 0) nonZero++;
                    return {
                        mode: app.mode,
                        totalFrames: app.totalFrames,
                        nonZero,
                        conn: document.getElementById('driver-connection-label')?.textContent || ''
                    };
                })()""",
                await_promise=False,
            )
            if last_state and last_state.get("totalFrames", 0) >= 2 and last_state.get("nonZero", 0) > 200:
                booted = True
                break
            time.sleep(0.25)
        assert booted, f"brucemod.wasm did not render non-black frames in browser; state={last_state}"
        assert last_state["mode"] == "preview"

        # 2. Dismiss boot warning, wait through ~2.5s boot animation, dismiss "New SD set up",
        #    and run `sd info` over Web Serial CLI once SerialCommandsHandlerTask starts.
        deadline_ser = time.monotonic() + 18.0
        ser_txt = ""
        sent_probe_at = 0.0
        while time.monotonic() < deadline_ser:
            ser_txt = cdp.eval_js("document.getElementById('serial-log').textContent", await_promise=False) or ""
            if "SD Status:" in ser_txt:
                break
            # Tap Enter (TCA8418 raw 67) while modals may be up, then probe `sd info`
            if "#" not in ser_txt:
                cdp.eval_js(
                    """(() => {
                        const app = window.cardputerWorkbench;
                        app.driver.pushKey(67, true);
                        setTimeout(() => app.driver.pushKey(67, false), 60);
                        return true;
                    })()""",
                    await_promise=False,
                )
                time.sleep(0.75)
            now = time.monotonic()
            if now - sent_probe_at >= 1.2:
                sent_probe_at = now
                cdp.eval_js("window.cardputerWorkbench.driver.sendSerial('sd info\\n')", await_promise=False)
            time.sleep(0.25)
        assert "SD Status: Mounted" in ser_txt, f"Expected 'SD Status: Mounted' from brucemod.wasm CLI, got:\n{ser_txt}"

        # 2b. Verify dropping a 24-bit .bmp image renders its RGB565 pixels onto the Cardputer canvas on the user's PC!
        bmp_ok = cdp.eval_js(
            """(async () => {
                const { encodeRgb565ToBmp } = await import("./js/bitmap_converter.js");
                const src = new Uint16Array(240 * 135);
                src.fill(0x07E0); // Pure RGB565 Green
                const bmpBytes = encodeRgb565ToBmp(src, 240, 135);
                const bmpFile = new File([bmpBytes], "splash_test.bmp", { type: "image/bmp" });
                await window.cardputerWorkbench.handleDroppedFiles([bmpFile]);
                const px = window.cardputerWorkbench.chassis.lastRgb565;
                const overlayBtn = document.getElementById("btn-clear-preview-overlay");
                return {
                    centerPixel: px[67 * 240 + 120],
                    overlayActive: window.cardputerWorkbench.previewOverlayActive,
                    resumeBtnVisible: overlayBtn && overlayBtn.style.display !== "none"
                };
            })()""",
            await_promise=True,
        )
        assert bmp_ok["centerPixel"] == 0x07E0
        assert bmp_ok["overlayActive"] is True
        assert bmp_ok["resumeBtnVisible"] is True

        # 3. Verify dropping an ESP32-S3 .bin file in Preview Mode triggers the Hardware Mode guardrail
        #    AND safely escapes adversarial XSS filenames (Final Review Issue #2)!
        guardrail_ok = cdp.eval_js(
            """(async () => {
                window.__xss = 0;
                const fakeBin = new Uint8Array(320);
                fakeBin[0] = 0xE9;
                fakeBin[2] = 0x02;
                fakeBin[3] = 0x3F;
                fakeBin[12] = 0x09; // ESP32-S3 chip_id 0x0009
                const dv = new DataView(fakeBin.buffer);
                dv.setUint32(0x20, 0xABCD5432, true); // esp_app_desc_t magic
                const xssBinName = 'custom<img src=x onerror="window.__xss=1">.bin';
                const file = new File([fakeBin], xssBinName, { type: "application/octet-stream" });
                const xssTxt = new File(["hi"], 'note<img src=x onerror="window.__xss=1">.txt', { type: "text/plain" });
                await window.cardputerWorkbench.handleDroppedFiles([xssTxt, file]);
                await new Promise(r => setTimeout(r, 80));
                const box = document.getElementById("guardrail-alert");
                const sdList = document.getElementById("sd-files-list");
                const btn = document.getElementById("btn-guardrail-switch-hw");
                return {
                    visible: box && box.style.display !== "none",
                    btnText: btn ? btn.textContent : "",
                    stillPreview: window.cardputerWorkbench.mode === "preview",
                    xssFired: window.__xss,
                    injectedImgs: (box ? box.querySelectorAll("img").length : 0) + (sdList ? sdList.querySelectorAll("img").length : 0)
                };
            })()""",
            await_promise=True,
        )
        assert guardrail_ok["visible"] is True
        assert "Switch to Hardware .bin Mode" in guardrail_ok["btnText"]
        assert guardrail_ok["stillPreview"] is True
        assert guardrail_ok["xssFired"] == 0 and guardrail_ok["injectedImgs"] == 0, f"DOM XSS via dropped filename: {guardrail_ok}"
    finally:
        cdp.close()
        _close_cdp_tab(tab_id)
        httpd.shutdown()
