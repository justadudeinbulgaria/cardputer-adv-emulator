import json
import struct
import subprocess
from pathlib import Path

import pytest

from cardputer_emu.client import CardputerCrashError, CardputerSession
from cardputer_emu.crash import parse_asan_report, symbolicate_xtensa_backtrace
from cardputer_emu.keymap import matrix_to_tca_raw

EMU_ROOT = Path(__file__).resolve().parents[1]
CLI_BIN = EMU_ROOT / "bin" / "cardputer-emu"


def _run_cli(session_dir: Path, *args: str, check: bool = True) -> subprocess.CompletedProcess:
    return subprocess.run(
        [str(CLI_BIN), "--session-dir", str(session_dir), *args],
        capture_output=True,
        text=True,
        check=check,
    )


def test_cli_lifecycle_keys_and_screen_with_dummy_backend(tmp_path):
    res = _run_cli(tmp_path, "start", "--backend", "dummy")
    start_info = json.loads(res.stdout)
    assert start_info["status"] == "running"
    assert start_info["backend"] == "dummy"

    try:
        _run_cli(tmp_path, "key", "enter")
        enter_raw = matrix_to_tca_raw(2, 13)
        wait_res = _run_cli(tmp_path, "wait-text", f"DUMMY_KEY_{enter_raw}", "--timeout-ms", "2000")
        wait_info = json.loads(wait_res.stdout)
        assert any(f"DUMMY_KEY_{enter_raw}" in t for t in wait_info["visible_text"])

        out_png = tmp_path / "out.png"
        _run_cli(tmp_path, "screen", "--png", str(out_png))
        png_bytes = out_png.read_bytes()
        assert png_bytes[:8] == b"\x89PNG\r\n\x1a\n"
        w, h = struct.unpack(">II", png_bytes[16:24])
        assert (w, h) == (240, 135)

        _run_cli(tmp_path, "serial", "--send", "ping\n")
        ser = _run_cli(tmp_path, "serial", "--tail", "20")
        assert "PONG:ping" in ser.stdout

        stop_res = _run_cli(tmp_path, "stop")
        assert json.loads(stop_res.stdout)["status"] == "stopped"
        assert not (tmp_path / "cardputer.shm").exists()
    finally:
        _run_cli(tmp_path, "stop", check=False)


def test_daemon_recovers_after_backend_sigabrt_crash(tmp_path):
    _run_cli(tmp_path, "start", "--backend", "dummy")
    # Instruct dummy backend to emit an ASan report and exit with SIGABRT (-6)
    _run_cli(tmp_path, "inject", "dummy-crash", "--kind", "asan")

    # Next command MUST exit non-zero and surface structured JSON crash_info
    bad = _run_cli(tmp_path, "key", ";", check=False)
    assert bad.returncode != 0
    payload = json.loads(bad.stdout or bad.stderr)
    assert payload["crashed"] is True
    assert payload["crash_info"]["kind"] == "asan"
    assert "src/foo.cpp:42" in "\n".join(payload["crash_info"]["frames"])

    # Python client also raises CardputerCrashError with structured crash_info
    with CardputerSession(session_dir=tmp_path) as sess:
        with pytest.raises(CardputerCrashError) as exc_info:
            sess.key("enter")
        assert exc_info.value.crash_info["kind"] == "asan"

    # Starting a fresh session over the crashed session directory MUST clean up stale state and succeed
    restart = _run_cli(tmp_path, "start", "--backend", "dummy")
    assert json.loads(restart.stdout)["status"] == "running"
    _run_cli(tmp_path, "stop")


def test_xtensa_backtrace_and_asan_parsers():
    sample = (
        "Guru Meditation Error: Core  1 panic'ed (LoadProhibited). Exception was unhandled.\n"
        "Backtrace: 0x42001234:0x3fce1000 0x42005678:0x3fce1020\n"
    )
    report = symbolicate_xtensa_backtrace(sample, elf_path=None)
    assert report is not None
    assert report.kind == "esp32_panic"
    assert "LoadProhibited" in report.summary
    assert report.frames[:2] == ["0x42001234", "0x42005678"]

    asan_sample = (
        "=================================================================\n"
        "==12345==ERROR: AddressSanitizer: heap-buffer-overflow on address 0x602000000014\n"
        "    #0 0x10001234 in parseFrame src/foo.cpp:42\n"
        "    #1 0x10005678 in loop src/main.cpp:632\n"
    )
    arep = parse_asan_report(asan_sample)
    assert arep is not None
    assert arep.kind == "asan"
    assert "heap-buffer-overflow" in arep.summary
    assert any("src/foo.cpp:42" in f for f in arep.frames)


def test_cli_hex_preservation_oversized_ble_reject_and_partial_radio_tx_reassembly(tmp_path):
    import struct
    from cardputer_emu.cli import _parse_extra_kv
    from cardputer_emu.shm import ShmView

    # 1. CLI --raw-ad-hex 00000000 must stay a string (preserve leading zeros)
    parsed = _parse_extra_kv(["--raw-ad-hex", "00000000", "--mac", "001122334455", "--burst", "5"])
    assert parsed["raw_ad_hex"] == "00000000"
    assert parsed["mac"] == "001122334455"
    assert parsed["burst"] == 5

    # 2. ShmView.drain_radio_tx_packets() retains split partial frames across reads
    shm = ShmView.open_or_create(tmp_path / "split.shm", create=True)
    try:
        frame = struct.pack("<HB", 5, 0x01) + b"ABCD"
        shm._ring_write(shm.raw.radio_tx_ring, frame[:4])
        assert shm.drain_radio_tx_packets() == []
        shm._ring_write(shm.raw.radio_tx_ring, frame[4:])
        assert shm.drain_radio_tx_packets() == [(0x01, b"ABCD")]
    finally:
        shm.close()

    # 3. Daemon rejects >255-byte BLE raw_ad_hex cleanly instead of raising struct.error
    with CardputerSession(session_dir=tmp_path / "sess") as emu:
        emu.start(backend="dummy")
        resp = emu._rpc(
            {"cmd": "inject", "kind": "ble-adv", "payload": {"raw_ad_hex": "aa" * 260}},
            raise_on_error=False,
        )
        assert resp["ok"] is False
        assert "255" in resp.get("error", "")
