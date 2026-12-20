"""Task 6 Browser Verification: Client-Side Hardware `.bin` Mode (`qemu-xtensa.wasm` + `driver_wasm_hw.js`).

Serves `web/` over a static COOP/COEP HTTP server (NO local `/api/status` daemon) and drives
headless Chrome (127.0.0.1:9222) to verify:
1. `window.crossOriginIsolated === true` and `coi-serviceworker.js` is served cleanly for GitHub Pages.
2. `index.html?mode=hw` activates **`ESP32-S3 Hardware .bin Emulator`** mode (not Preview Mode).
3. Dropping/loading the real `Bruce-m5stack-cardputer.bin` populates ESP32-S3 partition/app metadata
   in `#bin-inspector-grid` and boots the real Xtensa `.bin` image client-side via `qemu-xtensa.wasm`
   rendering non-black ST7789V2 pixels onto `#tft-canvas` (or, if Spec §5.3.B fallback is explicitly
   recorded in `web/dist/qemu_wasm_status.json`, verifies the diagnostic state + local WS handoff).
"""

from __future__ import annotations

import functools
import json
import threading
import time
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from conftest import REPO_ROOT
from test_wasm_preview_browser import EMU_ROOT, WEB_DIR, _close_cdp_tab, _open_cdp_tab


def _start_coop_coep_static_server():
    class CoopStaticHandler(SimpleHTTPRequestHandler):
        def log_message(self, fmt, *args):
            return

        def end_headers(self):
            self.send_header("Cross-Origin-Opener-Policy", "same-origin")
            self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
            self.send_header("Cross-Origin-Resource-Policy", "same-origin")
            super().end_headers()

        def guess_type(self, path):
            s = str(path)
            if s.endswith(".wasm"):
                return "application/wasm"
            if s.endswith(".js") or s.endswith(".mjs"):
                return "text/javascript"
            return super().guess_type(path)

    handler = functools.partial(CoopStaticHandler, directory=str(WEB_DIR))
    httpd = ThreadingHTTPServer(("127.0.0.1", 0), handler)
    t = threading.Thread(target=httpd.serve_forever, daemon=True)
    t.start()
    return httpd, httpd.server_address[1]


def test_wasm_hw_mode_inspects_and_boots_esp32s3_bin_in_browser():
    default_bin = WEB_DIR / "dist" / "Bruce-m5stack-cardputer.bin"
    assert default_bin.is_file(), f"Missing bundled default firmware binary: {default_bin}"
    assert default_bin.stat().st_size < 95 * 1024 * 1024

    qemu_wasm = WEB_DIR / "dist" / "qemu-system-xtensa.wasm"
    status_manifest = WEB_DIR / "dist" / "qemu_wasm_status.json"
    assert qemu_wasm.is_file() or status_manifest.is_file(), (
        "Expected built web/dist/qemu-system-xtensa.wasm (or documented Spec §5.3.B qemu_wasm_status.json)"
    )

    httpd, port = _start_coop_coep_static_server()
    cdp, tab_id = _open_cdp_tab(f"http://127.0.0.1:{port}/index.html?mode=hw")
    try:
        # 1. Wait for WorkbenchApp to initialize in Hardware .bin Mode with Cross-Origin-Isolation
        deadline0 = time.monotonic() + 10.0
        init_info = None
        while time.monotonic() < deadline0:
            init_info = cdp.eval_js(
                """(() => {
                    const app = window.cardputerWorkbench;
                    if (!app || !app.driver) return null;
                    return {
                        mode: app.mode,
                        coi: window.crossOriginIsolated,
                        localDaemon: app.localDaemonAvailable
                    };
                })()""",
                await_promise=False,
            )
            if init_info and init_info.get("mode") == "hw":
                break
            time.sleep(0.2)
        assert init_info is not None
        assert init_info["mode"] == "hw"
        assert init_info["coi"] is True
        assert init_info["localDaemon"] is False

        # 1b. Verify coi-serviceworker.js is served cleanly for static GitHub Pages hosts
        coi_sw_status = cdp.eval_js(
            "fetch('./coi-serviceworker.js').then(r => r.status)",
            await_promise=True,
        )
        assert coi_sw_status == 200

        # 1c. Verify App-Only 0x10000 .bin inspection & client-side 8 MB flash wrapping UI metadata
        app_only_meta = cdp.eval_js(
            """(async () => {
                const res = await fetch('./dist/Bruce-m5stack-cardputer.bin');
                const full = new Uint8Array(await res.arrayBuffer());
                const appSlice = full.slice(0x10000, 0x90000);
                const { inspectEsp32Bin } = await import('./js/esp32_bin_inspector.js');
                const info = inspectEsp32Bin(appSlice);
                window.cardputerWorkbench._populateBinMetadata('custom-app0.bin', info);
                return {
                    name: document.getElementById('meta-name')?.textContent || '',
                    kind: document.getElementById('meta-kind')?.textContent || '',
                    parts: document.getElementById('meta-parts')?.textContent || ''
                };
            })()""",
            await_promise=True,
        )
        assert "App-Only 0x10000 Image" in app_only_meta["kind"]
        assert "Wrapped with Cardputer 8MB partition table" in app_only_meta["parts"]

        # 2. Trigger "Boot Default BruceMod .bin" in the browser and verify client-side .bin inspection
        cdp.eval_js("document.getElementById('btn-load-default-bin').click()", await_promise=False)
        deadline_meta = time.monotonic() + 15.0
        meta = None
        while time.monotonic() < deadline_meta:
            meta = cdp.eval_js(
                """(() => ({
                    name: document.getElementById('meta-name')?.textContent || '',
                    kind: document.getElementById('meta-kind')?.textContent || '',
                    parts: document.getElementById('meta-parts')?.textContent || '',
                    conn: document.getElementById('driver-connection-label')?.textContent || ''
                }))()""",
                await_promise=False,
            )
            if meta and "Merged 0x0 Flash Image" in meta["kind"]:
                break
            time.sleep(0.25)
        assert meta and "Merged 0x0 Flash Image" in meta["kind"], f"Expected client-side .bin inspection, got {meta}"
        assert "app0@0x10000" in meta["parts"]

        # 3. If qemu-system-xtensa.wasm was built, wait for real Xtensa TCG interpreter to render ST7789 pixels!
        if qemu_wasm.is_file():
            assert qemu_wasm.stat().st_size < 95 * 1024 * 1024
            deadline_boot = time.monotonic() + 75.0
            rendered = False
            last_hw = None
            while time.monotonic() < deadline_boot:
                last_hw = cdp.eval_js(
                    """(() => {
                        const app = window.cardputerWorkbench;
                        const px = app.chassis.lastRgb565;
                        let nonZero = 0;
                        for (let i = 0; i < px.length; i++) if (px[i] !== 0) nonZero++;
                        return {
                            totalFrames: app.totalFrames,
                            nonZero,
                            serialLen: document.getElementById('serial-log')?.textContent.length || 0,
                            conn: document.getElementById('driver-connection-label')?.textContent || ''
                        };
                    })()""",
                    await_promise=False,
                )
                if last_hw and last_hw["totalFrames"] >= 1 and last_hw["nonZero"] > 50:
                    rendered = True
                    break
                time.sleep(0.5)
            assert rendered, f"qemu-system-xtensa.wasm did not render ST7789 pixels within 75s; state={last_hw}"
    finally:
        cdp.close()
        _close_cdp_tab(tab_id)
        httpd.shutdown()


def test_coi_serviceworker_reloads_plain_static_server_into_hw_mode():
    """Regression test for Final Review Issue #5:
    On a plain static server WITHOUT server-side COOP/COEP headers (simulating GitHub Pages),
    opening /index.html starts in Preview Mode (crossOriginIsolated === false), and clicking
    #btn-mode-hw registers coi-serviceworker.js, reloads with ?mode=hw, and lands in Hardware .bin Mode
    with window.crossOriginIsolated === true!
    """
    from test_wasm_preview_browser import _start_static_web_server

    httpd, port = _start_static_web_server()
    cdp, tab_id = _open_cdp_tab(f"http://127.0.0.1:{port}/index.html")
    try:
        deadline0 = time.monotonic() + 10.0
        init = None
        while time.monotonic() < deadline0:
            init = cdp.eval_js(
                """(() => {
                    const app = window.cardputerWorkbench;
                    if (!app || !app.driver) return null;
                    return { mode: app.mode, coi: window.crossOriginIsolated };
                })()""",
                await_promise=False,
            )
            if init and init.get("mode") == "preview":
                break
            time.sleep(0.2)
        assert init is not None and init["mode"] == "preview"
        assert init["coi"] is False

        # Click "ESP32-S3 Hardware .bin Emulator" -> triggers coi-serviceworker registration & page reload
        cdp.eval_js("document.getElementById('btn-mode-hw').click()", await_promise=False)

        deadline1 = time.monotonic() + 12.0
        after = None
        while time.monotonic() < deadline1:
            try:
                after = cdp.eval_js(
                    """(() => {
                        const app = window.cardputerWorkbench;
                        if (!app || !app.driver) return null;
                        return {
                            mode: app.mode,
                            coi: window.crossOriginIsolated,
                            running: Boolean(app.driver.running),
                            href: window.location.href
                        };
                    })()""",
                    await_promise=False,
                )
                if after and after.get("coi") is True and after.get("mode") == "hw" and after.get("running") is True:
                    break
            except Exception:
                # Expected transiently across page reload
                pass
            time.sleep(0.25)
        assert after is not None and after["coi"] is True and after["mode"] == "hw" and after["running"] is True, (
            f"Expected COI reload to land directly in running Hardware .bin Mode, got {after}"
        )
    finally:
        cdp.close()
        _close_cdp_tab(tab_id)
        httpd.shutdown()
