import ctypes
import struct
import subprocess
import zlib
from pathlib import Path

import pytest

from cardputer_emu.keymap import (
    KEY_MATRIX_4X14,
    key_name_to_events,
    matrix_to_tca_raw,
    text_to_events,
)
from cardputer_emu.shm import CARDPUTER_SHM_MAGIC, SHM_BYTE_SIZE, ShmView

EMU_ROOT = Path(__file__).resolve().parents[1]
COMMON_DIR = EMU_ROOT / "common"


def firmware_map_raw_to_physical(keyvalue: int) -> tuple[int, int]:
    """Exact replica of boards/m5stack-cardputer/interface.cpp:62-74."""
    u = keyvalue % 10
    t = keyvalue // 10
    if 1 <= u <= 8 and t <= 6:
        u0 = u - 1
        row = u0 & 0x03
        col = (t << 1) | (u0 >> 2)
        return row, col
    return 0xFF, 0xFF


@pytest.fixture(scope="module")
def c_lib(tmp_path_factory):
    import shutil
    out_dir = tmp_path_factory.mktemp("clib")
    dylib = out_dir / "libcardputer_models.so"
    cc_bin = shutil.which("clang") or shutil.which("cc") or "gcc"
    srcs = [
        str(COMMON_DIR / "tca8418_model.c"),
        str(COMMON_DIR / "es8311_model.c"),
        str(COMMON_DIR / "st7789_model.c"),
    ]
    subprocess.run(
        [cc_bin, "-std=c17", "-Wall", "-Wextra", "-Werror", "-O2", "-shared", "-fPIC", f"-I{COMMON_DIR}", *srcs, "-o", str(dylib)],
        check=True,
    )
    lib = ctypes.CDLL(str(dylib))

    lib.cardputer_shm_size.restype = ctypes.c_size_t
    lib.tca8418_state_size.restype = ctypes.c_size_t
    lib.tca8418_init.argtypes = [ctypes.c_void_p]
    lib.tca8418_push_key.argtypes = [ctypes.c_void_p, ctypes.c_uint8, ctypes.c_bool]
    lib.tca8418_i2c_write.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_uint8), ctypes.c_size_t]
    lib.tca8418_i2c_write.restype = ctypes.c_int
    lib.tca8418_i2c_read.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_uint8), ctypes.c_size_t]
    lib.tca8418_i2c_read.restype = ctypes.c_int
    lib.tca8418_irq_active.argtypes = [ctypes.c_void_p]
    lib.tca8418_irq_active.restype = ctypes.c_bool

    lib.es8311_state_size.restype = ctypes.c_size_t
    lib.es8311_init.argtypes = [ctypes.c_void_p]
    lib.es8311_i2c_write.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_uint8), ctypes.c_size_t]
    lib.es8311_i2c_write.restype = ctypes.c_int
    lib.es8311_i2c_read.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_uint8), ctypes.c_size_t]
    lib.es8311_i2c_read.restype = ctypes.c_int
    lib.es8311_speaker_enabled.argtypes = [ctypes.c_void_p]
    lib.es8311_speaker_enabled.restype = ctypes.c_bool
    lib.es8311_mic_enabled.argtypes = [ctypes.c_void_p]
    lib.es8311_mic_enabled.restype = ctypes.c_bool

    lib.st7789_state_size.restype = ctypes.c_size_t
    lib.st7789_init.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_uint16)]
    lib.st7789_reset.argtypes = [ctypes.c_void_p]
    lib.st7789_spi_byte.argtypes = [ctypes.c_void_p, ctypes.c_bool, ctypes.c_uint8]

    return lib


def _i2c_write(write_fn, state, data: list[int]) -> int:
    arr = (ctypes.c_uint8 * len(data))(*data)
    return write_fn(state, arr, len(data))


def _i2c_read_reg(write_fn, read_fn, state, reg: int) -> int:
    _i2c_write(write_fn, state, [reg])
    out = (ctypes.c_uint8 * 1)()
    read_fn(state, out, 1)
    return int(out[0])


def test_every_4x14_key_roundtrips_through_firmware_mapping():
    assert len(KEY_MATRIX_4X14) == 4
    for row in range(4):
        assert len(KEY_MATRIX_4X14[row]) == 14
        for col in range(14):
            raw = matrix_to_tca_raw(row, col)
            assert 1 <= raw <= 68
            assert firmware_map_raw_to_physical(raw) == (row, col)


def test_key_names_and_auto_shift_text_events():
    enter_ev = key_name_to_events("enter")
    enter_raw = matrix_to_tca_raw(2, 13)
    assert enter_ev == [(enter_raw, True), (enter_raw, False)]

    opt_ev = key_name_to_events("opt")
    assert opt_ev == [(matrix_to_tca_raw(3, 1), True), (matrix_to_tca_raw(3, 1), False)]

    shift_raw = matrix_to_tca_raw(2, 1)
    a_raw = matrix_to_tca_raw(2, 2)
    one_raw = matrix_to_tca_raw(0, 1)
    seq = text_to_events("aA!")
    assert seq == [
        (a_raw, True),
        (a_raw, False),
        (shift_raw, True),
        (a_raw, True),
        (a_raw, False),
        (shift_raw, False),
        (shift_raw, True),
        (one_raw, True),
        (one_raw, False),
        (shift_raw, False),
    ]


def test_tca8418_fifo_overflow_and_irq_hold(c_lib):
    state = ctypes.create_string_buffer(c_lib.tca8418_state_size())
    c_lib.tca8418_init(state)
    # Enable KE_IEN (bit 0) in CFG register 0x01
    _i2c_write(c_lib.tca8418_i2c_write, state, [0x01, 0x01])
    assert not c_lib.tca8418_irq_active(state)

    # Push 12 events (exceeding 10-entry FIFO)
    for i in range(12):
        raw = matrix_to_tca_raw(0, i % 10)
        c_lib.tca8418_push_key(state, raw, (i % 2) == 0)

    # KEY_LCK_EC (0x03) must report count=10 and KE_OVERFLOW (0x10) => 0x1A
    lck_ec = _i2c_read_reg(c_lib.tca8418_i2c_write, c_lib.tca8418_i2c_read, state, 0x03)
    assert lck_ec == 0x1A
    assert c_lib.tca8418_irq_active(state)

    # Attempt to clear INT_STAT (0x02) while 10 events remain -> K_INT (0x01) MUST stay set!
    _i2c_write(c_lib.tca8418_i2c_write, state, [0x02, 0x01])
    int_stat = _i2c_read_reg(c_lib.tca8418_i2c_write, c_lib.tca8418_i2c_read, state, 0x02)
    assert (int_stat & 0x01) == 0x01
    assert c_lib.tca8418_irq_active(state)

    # Drain all 10 queued events from KEY_EVENT_A (0x04)
    popped = []
    for _ in range(10):
        ev = _i2c_read_reg(c_lib.tca8418_i2c_write, c_lib.tca8418_i2c_read, state, 0x04)
        popped.append(ev)
    assert (popped[0] & 0x80) == 0x80
    assert (popped[0] & 0x7F) == matrix_to_tca_raw(0, 0)
    assert (popped[1] & 0x80) == 0x00
    assert (popped[1] & 0x7F) == matrix_to_tca_raw(0, 1)

    # Now FIFO count == 0; clearing INT_STAT (write 0x01) clears K_INT and releases GPIO 11 IRQ
    _i2c_write(c_lib.tca8418_i2c_write, state, [0x02, 0x01])
    int_stat_after = _i2c_read_reg(c_lib.tca8418_i2c_write, c_lib.tca8418_i2c_read, state, 0x02)
    assert (int_stat_after & 0x01) == 0x00
    assert not c_lib.tca8418_irq_active(state)


def test_es8311_speaker_and_mic_sequences_match_interface_cpp(c_lib):
    state = ctypes.create_string_buffer(c_lib.es8311_state_size())
    c_lib.es8311_init(state)
    assert not c_lib.es8311_speaker_enabled(state)
    assert not c_lib.es8311_mic_enabled(state)

    # Exact speaker enable sequence from boards/m5stack-cardputer/interface.cpp:418-428
    spkr_on = [
        (0x00, 0x80),
        (0x01, 0xB5),
        (0x02, 0x18),
        (0x0D, 0x01),
        (0x12, 0x00),
        (0x13, 0x10),
        (0x32, 0xBF),
        (0x37, 0x08),
    ]
    for reg, val in spkr_on:
        _i2c_write(c_lib.es8311_i2c_write, state, [reg, val])
    assert c_lib.es8311_speaker_enabled(state)

    # Exact mic enable & disable sequences from boards/m5stack-cardputer/interface.cpp:444-466
    mic_on = [
        (0x00, 0x80),
        (0x01, 0xBA),
        (0x02, 0x18),
        (0x0D, 0x01),
        (0x0E, 0x02),
        (0x14, 0x10),
        (0x17, 0xBF),
        (0x1C, 0x6A),
    ]
    for reg, val in mic_on:
        _i2c_write(c_lib.es8311_i2c_write, state, [reg, val])
    assert c_lib.es8311_mic_enabled(state)

    mic_off = [(0x0D, 0xFC), (0x0E, 0x6A), (0x00, 0x00)]
    for reg, val in mic_off:
        _i2c_write(c_lib.es8311_i2c_write, state, [reg, val])
    assert not c_lib.es8311_mic_enabled(state)
    assert not c_lib.es8311_speaker_enabled(state)


def _decode_png_rgb(png_bytes: bytes) -> tuple[int, int, bytes]:
    assert png_bytes[:8] == b"\x89PNG\r\n\x1a\n"
    pos = 8
    width = height = 0
    idat = bytearray()
    while pos < len(png_bytes):
        length = struct.unpack(">I", png_bytes[pos : pos + 4])[0]
        ctype = png_bytes[pos + 4 : pos + 8]
        cdata = png_bytes[pos + 8 : pos + 8 + length]
        pos += 12 + length
        if ctype == b"IHDR":
            width, height, bit_depth, color_type = struct.unpack(">IIBB", cdata[:10])
            assert bit_depth == 8 and color_type == 2
        elif ctype == b"IDAT":
            idat.extend(cdata)
        elif ctype == b"IEND":
            break
    raw = zlib.decompress(bytes(idat))
    stride = 1 + width * 3
    assert len(raw) == height * stride
    rows = bytearray()
    for y in range(height):
        assert raw[y * stride] == 0  # filter type None
        rows.extend(raw[y * stride + 1 : (y + 1) * stride])
    return width, height, bytes(rows)


def test_st7789_caset_raset_ramwr_renders_240x135_png(c_lib, tmp_path):
    assert c_lib.cardputer_shm_size() == SHM_BYTE_SIZE
    shm_path = tmp_path / "cardputer.shm"
    shm = ShmView.open_or_create(shm_path, create=True)
    assert shm.magic == CARDPUTER_SHM_MAGIC

    state = ctypes.create_string_buffer(c_lib.st7789_state_size())
    fb_ptr = shm.framebuffer_ctypes_ptr()
    c_lib.st7789_init(state, fb_ptr)

    def cmd(c: int, *data: int):
        c_lib.st7789_spi_byte(state, False, c)
        for b in data:
            c_lib.st7789_spi_byte(state, True, b)

    # Landscape ROTATION=1 on ST7789_2_DRIVER uses MADCTL = MV|MX (0x60), colstart=40, rowstart=53 (or 52)
    cmd(0x01)  # SWRESET
    cmd(0x11)  # SLPOUT
    cmd(0x36, 0x60)  # MADCTL landscape 240x135
    # Write pure red RGB565 (0xF800) at logical (0, 0) => CASET 40..40, RASET 53..53
    cmd(0x2A, 0x00, 40, 0x00, 40)
    cmd(0x2B, 0x00, 53, 0x00, 53)
    cmd(0x2C, 0xF8, 0x00)
    # Write pure blue RGB565 (0x001F) at logical (239, 134) => CASET 279..279, RASET 187..187
    cmd(0x2A, 279 >> 8, 279 & 0xFF, 279 >> 8, 279 & 0xFF)
    cmd(0x2B, 0x00, 187, 0x00, 187)
    cmd(0x2C, 0x00, 0x1F)

    h1 = shm.frame_hash()
    png = shm.read_png_bytes()
    w, h, rgb = _decode_png_rgb(png)
    assert (w, h) == (240, 135)
    assert rgb[0:3] == bytes([248, 0, 0]) or rgb[0:3] == bytes([255, 0, 0])
    last_px = (134 * 240 + 239) * 3
    assert rgb[last_px + 2] >= 248 and rgb[last_px] == 0

    # Key event ring in shm roundtrips cleanly
    shm.push_key_event(matrix_to_tca_raw(2, 13), True)
    assert shm.pop_key_event() == (matrix_to_tca_raw(2, 13), True)
    assert shm.pop_key_event() is None
    assert shm.frame_hash() == h1
    shm.close()
