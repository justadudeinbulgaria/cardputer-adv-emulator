"""Unified agent CLI (`cardputer-emu`) for driving Native and QEMU Cardputer ADV sessions."""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

from cardputer_emu.client import (
    CardputerCrashError,
    CardputerEmulatorError,
    CardputerSession,
    CardputerTimeoutError,
)
from cardputer_emu.protocol import default_session_dir


_STRING_ONLY_KEYS = frozenset({"mac", "bssid", "ssid", "name", "nmea", "text", "hex"})


def _parse_extra_kv(unknown: list[str]) -> dict:
    out: dict = {}
    i = 0
    while i < len(unknown):
        tok = unknown[i]
        if tok.startswith("--"):
            key = tok[2:].replace("-", "_")
            if i + 1 < len(unknown) and not unknown[i + 1].startswith("--"):
                val: str | int | bool = unknown[i + 1]
                i += 2
                if key not in _STRING_ONLY_KEYS and not key.endswith("_hex"):
                    try:
                        val = int(val)
                    except ValueError:
                        pass
                out[key] = val
            else:
                out[key] = True
                i += 1
        else:
            i += 1
    return out


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(prog="cardputer-emu", description="Cardputer ADV dual-tier emulator CLI")
    ap.add_argument("--session-dir", default=str(default_session_dir()))
    sub = ap.add_subparsers(dest="subcmd", required=True)

    p_start = sub.add_parser("start")
    p_start.add_argument("--backend", choices=["native", "qemu", "dummy"], default="native")
    p_start.add_argument("--profile", choices=["adv", "std"], default="adv")
    p_start.add_argument("--firmware-bin", "--firmware", dest="firmware_bin", default=None)
    p_start.add_argument("--elf", default=None)
    p_start.add_argument("--sd", "--sd-img", dest="sd", default=None)
    p_start.add_argument("--no-sd", action="store_true")
    p_start.add_argument("--fresh-flash", action="store_true")
    p_start.add_argument("--heap-limit", type=int, default=327680)

    sub.add_parser("status")
    sub.add_parser("stop")
    sub.add_parser("reset")
    sub.add_parser("diag")

    p_key = sub.add_parser("key")
    p_key.add_argument("keys", nargs="+")
    p_key.add_argument("--hold-ms", type=int, default=45)

    p_combo = sub.add_parser("combo")
    p_combo.add_argument("keys", nargs="+")
    p_combo.add_argument("--hold-ms", type=int, default=45)

    p_type = sub.add_parser("type")
    p_type.add_argument("text")
    p_type.add_argument("--hold-ms", type=int, default=35)

    p_hold = sub.add_parser("hold")
    p_hold.add_argument("target")
    p_hold.add_argument("--ms", type=int, default=1000)

    p_screen = sub.add_parser("screen")
    p_screen.add_argument("--png", default=None)
    p_screen.add_argument("--json", action="store_true", dest="as_json")

    p_wait = sub.add_parser("wait-text")
    p_wait.add_argument("substring")
    p_wait.add_argument("--timeout-ms", type=int, default=5000)
    p_wait.add_argument("--case-sensitive", action="store_true")

    p_ser = sub.add_parser("serial")
    p_ser.add_argument("--tail", type=int, default=100)
    p_ser.add_argument("--send", default=None)

    p_inj = sub.add_parser("inject")
    p_inj.add_argument("kind")

    p_ui = sub.add_parser("ui", help="Launch interactive Option A Web Workbench UI")
    p_ui.add_argument("--backend", choices=["qemu", "native", "dummy"], default="qemu")
    p_ui.add_argument("--profile", choices=["adv", "std"], default="adv")
    p_ui.add_argument("--firmware-bin", "--firmware", dest="firmware_bin", default=None)
    p_ui.add_argument("--elf", default=None)
    p_ui.add_argument("--sd", "--sd-img", dest="sd", default=None)
    p_ui.add_argument("--no-sd", action="store_true")
    p_ui.add_argument("--fresh-flash", action="store_true")
    p_ui.add_argument("--host", default="127.0.0.1")
    p_ui.add_argument("--port", type=int, default=8765)
    p_ui.add_argument("--no-open", action="store_true")
    p_ui.add_argument("--no-attach", action="store_true")

    args, extra = ap.parse_known_args(argv)
    if extra and args.subcmd != "inject":
        ap.error(f"unrecognized arguments: {' '.join(extra)}")
    sess = CardputerSession(session_dir=Path(args.session_dir))

    try:
        if args.subcmd == "start":
            res = sess.start(
                backend=args.backend,
                profile=args.profile,
                firmware_bin=args.firmware_bin,
                elf_path=args.elf,
                sd_path=args.sd,
                no_sd=args.no_sd,
                fresh_flash=args.fresh_flash,
                heap_limit=args.heap_limit,
            )
            # Do not auto-stop on CLI exit!
            sess._owns_daemon = False
            print(json.dumps(res))
            return 0
        if args.subcmd == "status":
            print(json.dumps(sess.status()))
            return 0
        if args.subcmd == "stop":
            print(json.dumps(sess.stop()))
            return 0
        if args.subcmd == "reset":
            print(json.dumps(sess.reset()))
            return 0
        if args.subcmd == "diag":
            d = sess.diag()
            print(json.dumps(d))
            return 1 if d.get("crashed") else 0
        if args.subcmd == "key":
            print(json.dumps(sess.key(*args.keys, hold_ms=args.hold_ms)))
            return 0
        if args.subcmd == "combo":
            print(json.dumps(sess.combo(*args.keys, hold_ms=args.hold_ms)))
            return 0
        if args.subcmd == "type":
            print(json.dumps(sess.type_text(args.text, hold_ms=args.hold_ms)))
            return 0
        if args.subcmd == "hold":
            print(json.dumps(sess.hold(args.target, ms=args.ms)))
            return 0
        if args.subcmd == "screen":
            if args.png:
                sess.screen_png(args.png)
            info = sess.screen_json()
            if args.png:
                info["png_path"] = str(Path(args.png).resolve())
            print(json.dumps(info))
            return 0
        if args.subcmd == "wait-text":
            print(json.dumps(sess.wait_text(args.substring, timeout_ms=args.timeout_ms, case_sensitive=args.case_sensitive)))
            return 0
        if args.subcmd == "serial":
            if args.send is not None:
                res = sess.serial_send(args.send)
                print("\n".join(res.get("lines") or []))
            else:
                print(sess.serial_tail(args.tail))
            return 0
        if args.subcmd == "inject":
            kv = _parse_extra_kv(extra)
            print(json.dumps(sess.inject(args.kind, **kv)))
            return 0
        if args.subcmd == "ui":
            from cardputer_emu.web_server import run_ui_command

            return run_ui_command(
                session_dir=Path(args.session_dir),
                backend=args.backend,
                profile=args.profile,
                firmware_bin=args.firmware_bin,
                elf_path=args.elf,
                sd_path=args.sd,
                no_sd=args.no_sd,
                fresh_flash=args.fresh_flash,
                host=args.host,
                port=args.port,
                open_browser=not args.no_open,
                attach_existing=not args.no_attach,
            )
    except (CardputerCrashError, CardputerTimeoutError) as exc:
        print(json.dumps(exc.response))
        return 2
    except CardputerEmulatorError as exc:
        print(json.dumps({"ok": False, "error": str(exc)}), file=sys.stderr)
        return 1

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
