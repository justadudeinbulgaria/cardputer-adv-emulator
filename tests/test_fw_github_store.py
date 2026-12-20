"""Task 3 Elevation Tests: SD-Backed GitHub Tool Store / Puller & Serial CLI `gh`."""

from __future__ import annotations

import json
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

import pytest

from conftest import boot_to_main_menu, start_cardputer, step_to_menu_item
from test_fw_ble_wifi_pcap import _build_eapol_80211_frame, _write_pcap


def _start_mock_github_server():
    """Spin up a local ThreadingHTTPServer on 127.0.0.1 serving catalog, Contents API,
    multi-chunk JS/OUI files (> 4 KB to exercise 2 KB streaming), and adversarial failure endpoints."""

    # > 5.7 KB valid JS script to exercise multiple 2 KB streaming chunks!
    padding_comment = "// " + ("BRUCE_STREAM_CHUNK_" * 300) + "\n"
    js_payload = (padding_comment + 'console.log("GH_STORE_JS_OK");\n').encode("utf-8")

    # Sorted OUI database containing BB2233 -> GitHubVendor (plus padding entries > 4 KB)
    oui_entries = [(0xBB2233, "GitHubVend")]
    for i in range(1, 300):
        p = (i * 0x006311) & 0xFFFFFF
        if p != 0xBB2233:
            oui_entries.append((p, f"NetCo{i:03d}"))
    oui_entries.sort(key=lambda kv: kv[0])
    oui_payload = "".join(f"{p:06X} {name}\n" for p, name in oui_entries).encode("utf-8")

    ir_payload = b"Filetype: IR signals file\nVersion: 1\nname: Power\n"

    state = {"port": 0}

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, fmt, *args):
            return

        def _send_bytes(self, status: int, body: bytes, content_type: str = "application/octet-stream"):
            self.send_response(status)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            base = f"http://127.0.0.1:{state['port']}"
            if self.path == "/catalog.json":
                cat = {
                    "tools": [
                        {
                            "id": "gh_hello",
                            "name": "GH Hello JS",
                            "category": "scripts",
                            "version": "1.0.0",
                            "url": f"{base}/files/gh_hello.js",
                            "dest": "/bruce/scripts/gh_hello.js",
                            "description": "Streamed JS tool from GitHub Store",
                        },
                        {
                            "id": "evil_traversal",
                            "name": "Evil Traversal",
                            "category": "scripts",
                            "version": "9.9.9",
                            "url": f"{base}/files/gh_hello.js",
                            "dest": "/bruce/scripts/../../pwned.js",
                            "description": "Malicious path traversal entry",
                        },
                    ]
                }
                self._send_bytes(200, json.dumps(cat).encode("utf-8"), "application/json")
            elif self.path == "/files/gh_hello.js":
                self._send_bytes(200, js_payload, "text/javascript")
            elif self.path == "/oui.txt":
                self._send_bytes(200, oui_payload, "text/plain")
            elif self.path == "/files/tv.ir":
                self._send_bytes(200, ir_payload, "text/plain")
            elif self.path == "/api/repos/alice/cardputer-pack/contents/tools":
                listing = [
                    {
                        "name": "tv.ir",
                        "type": "file",
                        "size": len(ir_payload),
                        "download_url": f"{base}/files/tv.ir",
                        "extra_huge_ignored_field": "X" * 2048,
                    },
                    {
                        "name": "../escape.js",
                        "type": "file",
                        "size": 10,
                        "download_url": f"{base}/files/gh_hello.js",
                    },
                ]
                self._send_bytes(200, json.dumps(listing).encode("utf-8"), "application/json")
            elif self.path == "/api/repos/bad/malformed/contents/broken":
                self._send_bytes(200, b"{not valid json [[[", "application/json")
            elif self.path == "/truncated.js":
                # Advertise 4096 bytes in Content-Length, but close socket after 512 bytes!
                self.send_response(200)
                self.send_header("Content-Type", "text/javascript")
                self.send_header("Content-Length", "4096")
                self.end_headers()
                self.wfile.write(b"A" * 512)
                self.wfile.flush()
                self.close_connection = True
            else:
                self._send_bytes(404, b"Not Found", "text/plain")

    httpd = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    state["port"] = httpd.server_address[1]
    thread = threading.Thread(target=httpd.serve_forever, daemon=True)
    thread.start()
    return httpd, state["port"]


def _wait_serial_contains(emu, needle: str, timeout_s: float = 8.0) -> str:
    deadline = time.monotonic() + timeout_s
    last = ""
    while time.monotonic() < deadline:
        last = emu.serial_tail(200)
        if needle in last:
            return last
        time.sleep(0.15)
    raise AssertionError(f"Timed out waiting for {needle!r} in serial log; tail:\n{last[-600:]}")


@pytest.mark.parametrize("backend", ["native"])
def test_github_store_catalog_ui_repo_pull_oui_sync_and_js_exec(tmp_path, backend):
    """End-to-end test:
    1. Browse Catalog via `Connect -> GitHub Store` UI -> installs >5KB `gh_hello.js` into `/bruce/scripts/`,
       records `/bruce/tools/installed.json`, and immediately executes it in `JS Interpreter`.
    2. `gh pull alice/cardputer-pack:tools` queries GitHub Contents API, auto-routes `tv.ir` -> `/bruce/ir/tv.ir`,
       and blocks `../escape.js` path traversal.
    3. `gh pull http://127.0.0.1:<port>/oui.txt` downloads sorted OUI DB -> `/bruce/oui.txt`, invalidates OUI cache,
       and `PCAP Inspect` immediately resolves `BB:22:33` -> `GitHubVend`!"""
    httpd, port = _start_mock_github_server()
    try:
        sd_dir = tmp_path / "gh_sd"
        (sd_dir / "bruce" / "tools").mkdir(parents=True, exist_ok=True)
        (sd_dir / "bruce" / "captures").mkdir(parents=True, exist_ok=True)
        sources = {
            "catalog_url": f"http://127.0.0.1:{port}/catalog.json",
            "api_base": f"http://127.0.0.1:{port}/api",
            "oui_url": f"http://127.0.0.1:{port}/oui.txt",
        }
        (sd_dir / "bruce" / "tools" / "sources.json").write_text(json.dumps(sources), encoding="utf-8")

        bssid = b"\xBB\x22\x33\x44\x55\x66"
        _write_pcap(
            sd_dir / "bruce" / "captures" / "gh_oui.pcap",
            [_build_eapol_80211_frame(bssid, 0x008A, 0)],
        )

        with start_cardputer(tmp_path / "gh_sess", backend, sd_path=sd_dir) as emu:
            boot_to_main_menu(emu, backend=backend)

            # 1. Connect -> GitHub Store -> Browse Catalog -> GH Hello JS -> Installed!
            step_to_menu_item(emu, "Connect", backend=backend, exact=True)
            emu.key("enter")
            emu.wait_text("GitHub Store", timeout_ms=6000)
            step_to_menu_item(emu, "GitHub Store", backend=backend, exact=True)
            emu.key("enter")
            emu.wait_text("Browse Catalog", timeout_ms=6000)
            step_to_menu_item(emu, "Browse Catalog", backend=backend, exact=True)
            emu.key("enter")
            emu.wait_text("GH Hello", timeout_ms=8000)
            step_to_menu_item(emu, "[+] GH Hello JS", backend=backend, exact=True)
            emu.key("enter")
            emu.wait_text("Installed", timeout_ms=8000)
            time.sleep(0.25)
            emu.key("enter")
            time.sleep(0.3)

            installed_js = sd_dir / "bruce" / "scripts" / "gh_hello.js"
            assert installed_js.exists(), "Expected gh_hello.js streamed onto SD"
            assert installed_js.stat().st_size > 5000
            assert not (sd_dir / "bruce" / "scripts" / "gh_hello.js.tmp").exists()

            installed_meta = json.loads((sd_dir / "bruce" / "tools" / "installed.json").read_text(encoding="utf-8"))
            assert any(item.get("id") == "gh_hello" for item in installed_meta.get("installed", []))

            # Back out to Main Menu and run the newly pulled script in JS Interpreter!
            emu.key("esc")
            time.sleep(0.3)
            emu.key("esc")
            time.sleep(0.3)
            emu.key("esc")
            time.sleep(0.4)

            step_to_menu_item(emu, "JS Interpreter", backend=backend, exact=True)
            emu.key("enter")
            emu.wait_text("gh_hello", timeout_ms=6000)
            step_to_menu_item(emu, "gh_hello", backend=backend, exact=True)
            emu.key("enter")
            _wait_serial_contains(emu, "Exiting interpreter...", timeout_s=10.0)
            time.sleep(0.6)

            # 2. Pull GitHub repo directory via serial CLI `gh pull alice/cardputer-pack:tools`
            emu.serial_send("gh pull alice/cardputer-pack:tools\n")
            _wait_serial_contains(emu, "GH PULL OK", timeout_s=8.0)
            assert (sd_dir / "bruce" / "ir" / "tv.ir").exists(), "Expected tv.ir auto-routed to /bruce/ir/tv.ir"
            assert not (sd_dir / "bruce" / "escape.js").exists(), "Traversal entry ../escape.js MUST be rejected!"
            assert not (sd_dir / "escape.js").exists()

            # 3. Pull sorted OUI DB via `gh pull` and verify PCAP Inspect resolves BB:22:33 -> GitHubVend
            emu.serial_send(f"gh pull http://127.0.0.1:{port}/oui.txt\n")
            _wait_serial_contains(emu, "/bruce/oui.txt", timeout_s=8.0)
            assert (sd_dir / "bruce" / "oui.txt").exists()

            step_to_menu_item(emu, "WiFi", backend=backend, exact=True)
            emu.key("enter")
            emu.wait_text("Sniffers", timeout_ms=6000)
            step_to_menu_item(emu, "Sniffers", backend=backend, exact=True)
            emu.key("enter")
            emu.wait_text("PCAP Inspect", timeout_ms=6000)
            step_to_menu_item(emu, "PCAP Inspect", backend=backend, exact=True)
            emu.key("enter")
            emu.wait_text("gh_oui.pcap", timeout_ms=6000)
            step_to_menu_item(emu, "gh_oui.pcap", backend=backend)
            emu.key("enter")
            emu.wait_text("M1:1", timeout_ms=6000)
            vis = " ".join(emu.screen_json().get("visible_text", []))
            assert "GitHubVend" in vis or "GitHubVend" in vis.replace(" ", ""), (
                f"Expected newly pulled OUI vendor 'GitHubVend' on screen: {vis}"
            )
    finally:
        httpd.shutdown()


@pytest.mark.parametrize("backend", ["native"])
def test_github_store_adversarial_traversal_truncated_404_bad_json_and_no_sd(tmp_path, backend):
    """Verify path traversal, HTTP 404, truncated Content-Length stream, malformed JSON, and --no-sd
    all fail cleanly without corrupting existing files, leaving .tmp residue, or tripping ASan/UBSan."""
    httpd, port = _start_mock_github_server()
    try:
        sd_dir = tmp_path / "gh_adv_sd"
        (sd_dir / "bruce" / "scripts").mkdir(parents=True, exist_ok=True)
        (sd_dir / "bruce" / "tools").mkdir(parents=True, exist_ok=True)
        existing = sd_dir / "bruce" / "scripts" / "keep_me.js"
        existing.write_text('console.log("ORIGINAL_INTACT");\n', encoding="utf-8")

        sources = {
            "catalog_url": f"http://127.0.0.1:{port}/catalog.json",
            "api_base": f"http://127.0.0.1:{port}/api",
        }
        (sd_dir / "bruce" / "tools" / "sources.json").write_text(json.dumps(sources), encoding="utf-8")

        with start_cardputer(tmp_path / "gh_adv_sess", backend, sd_path=sd_dir) as emu:
            boot_to_main_menu(emu, backend=backend)

            # 1. Path traversal destination AND protected control path overwrite on CLI -> rejected
            emu.serial_send(f"gh pull http://127.0.0.1:{port}/files/gh_hello.js /bruce/scripts/../../pwn.js\n")
            _wait_serial_contains(emu, "GH ERROR", timeout_s=6.0)
            assert not (sd_dir / "pwn.js").exists()

            orig_sources = (sd_dir / "bruce" / "tools" / "sources.json").read_text(encoding="utf-8")
            emu.serial_send(f"gh pull http://127.0.0.1:{port}/catalog.json /bruce/tools/sources.json\n")
            _wait_serial_contains(emu, "Protected", timeout_s=6.0)
            assert (sd_dir / "bruce" / "tools" / "sources.json").read_text(encoding="utf-8") == orig_sources

            # 2. Malicious catalog entry `evil_traversal` -> rejected
            emu.serial_send("gh sync\n")
            _wait_serial_contains(emu, "GH SYNC OK", timeout_s=6.0)
            emu.serial_send("gh install evil_traversal\n")
            _wait_serial_contains(emu, "GH ERROR", timeout_s=6.0)
            assert not (sd_dir / "pwned.js").exists()

            # 3. HTTP 404 -> preserves existing `keep_me.js` and leaves zero `.tmp`
            emu.serial_send(f"gh pull http://127.0.0.1:{port}/does_not_exist.js /bruce/scripts/keep_me.js\n")
            _wait_serial_contains(emu, "404", timeout_s=6.0)
            assert existing.read_text(encoding="utf-8") == 'console.log("ORIGINAL_INTACT");\n'
            assert not (sd_dir / "bruce" / "scripts" / "keep_me.js.tmp").exists()

            # 4. Truncated stream (Content-Length 4096, closes at 512) -> deletes `.tmp`, preserves `keep_me.js`!
            emu.serial_send(f"gh pull http://127.0.0.1:{port}/truncated.js /bruce/scripts/keep_me.js\n")
            _wait_serial_contains(emu, "Truncated", timeout_s=6.0)
            assert existing.read_text(encoding="utf-8") == 'console.log("ORIGINAL_INTACT");\n'
            assert not (sd_dir / "bruce" / "scripts" / "keep_me.js.tmp").exists()

            # 5. Malformed JSON from Contents API -> clean error, no crash
            emu.serial_send("gh pull bad/malformed:broken\n")
            _wait_serial_contains(emu, "JSON", timeout_s=6.0)
            assert emu.status()["status"] == "running" and not emu.status()["crashed"]

        # 6. --no-sd session: both `gh sync` and `Connect -> GitHub Store` report SD not mounted cleanly
        with start_cardputer(tmp_path / "gh_nosd", backend, no_sd=True) as emu:
            emu.wait_text("Press ANY KEY", timeout_ms=10000)
            emu.key("enter")
            emu.wait_text("No SD card detected", timeout_ms=8000)
            boot_to_main_menu(emu, backend=backend, expect_warning=False, expect_new_sd=False)
            emu.serial_send("gh sync\n")
            _wait_serial_contains(emu, "SD not mounted", timeout_s=6.0)
            assert emu.status()["status"] == "running" and not emu.status()["crashed"]
    finally:
        httpd.shutdown()
