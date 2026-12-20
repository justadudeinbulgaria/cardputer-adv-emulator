"""Python mmap wrapper around CardputerShm + RGB565->PNG encoder."""

from __future__ import annotations

import ctypes
import mmap
import struct
import zlib
from pathlib import Path

CARDPUTER_SHM_MAGIC = 0x43504144
CARDPUTER_SHM_VERSION = 1
CARDPUTER_FB_WIDTH = 240
CARDPUTER_FB_HEIGHT = 135
CARDPUTER_FB_PIXELS = CARDPUTER_FB_WIDTH * CARDPUTER_FB_HEIGHT

CARDPUTER_PROFILE_ADV = 0
CARDPUTER_PROFILE_STD = 1

CARDPUTER_FLAG_SD_MOUNTED = 1 << 0
CARDPUTER_FLAG_ES8311_SPKR_ON = 1 << 1
CARDPUTER_FLAG_ES8311_MIC_ON = 1 << 2
CARDPUTER_FLAG_TCA8418_IRQ_LOW = 1 << 3

CARDPUTER_RADIO_WIFI_AP = 0x01
CARDPUTER_RADIO_WIFI_FRAME = 0x02
CARDPUTER_RADIO_BLE_ADV = 0x10
CARDPUTER_RADIO_BLE_CONN_CFG = 0x11
CARDPUTER_RADIO_BLE_TX_EVENT = 0x12


def _make_ring_cls(size: int):
    class _Ring(ctypes.Structure):
        _fields_ = [
            ("head", ctypes.c_uint32),
            ("tail", ctypes.c_uint32),
            ("data", ctypes.c_uint8 * size),
        ]

    _Ring._cap = size
    return _Ring


KeyRingC = _make_ring_cls(256)
SerialTxRingC = _make_ring_cls(65536)
SerialRxRingC = _make_ring_cls(4096)
GpsRxRingC = _make_ring_cls(8192)
TextRingC = _make_ring_cls(65536)
RadioRingC = _make_ring_cls(65536)


class CardputerShmC(ctypes.Structure):
    _fields_ = [
        ("magic", ctypes.c_uint32),
        ("version", ctypes.c_uint32),
        ("width", ctypes.c_uint32),
        ("height", ctypes.c_uint32),
        ("frame_seq", ctypes.c_uint64),
        ("profile", ctypes.c_uint32),
        ("flags", ctypes.c_uint32),
        ("free_heap", ctypes.c_uint32),
        ("min_free_heap", ctypes.c_uint32),
        ("battery_mv", ctypes.c_uint16),
        ("backlight", ctypes.c_uint8),
        ("gpio0_pressed", ctypes.c_uint8),
        ("rgb_led_color", ctypes.c_uint32),
        ("ir_tx_count", ctypes.c_uint32),
        ("last_ir_code", ctypes.c_uint32),
        ("reserved", ctypes.c_uint8 * 8),
        ("fb_rgb565", ctypes.c_uint16 * CARDPUTER_FB_PIXELS),
        ("key_ring", KeyRingC),
        ("serial_tx_ring", SerialTxRingC),
        ("serial_rx_ring", SerialRxRingC),
        ("gps_rx_ring", GpsRxRingC),
        ("text_ring", TextRingC),
        ("radio_rx_ring", RadioRingC),
        ("radio_tx_ring", RadioRingC),
    ]


SHM_BYTE_SIZE = ctypes.sizeof(CardputerShmC)


def _png_chunk(tag: bytes, data: bytes) -> bytes:
    crc = zlib.crc32(tag)
    crc = zlib.crc32(data, crc) & 0xFFFFFFFF
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)


def rgb565_to_png(fb_bytes: bytes, width: int = CARDPUTER_FB_WIDTH, height: int = CARDPUTER_FB_HEIGHT) -> bytes:
    """Encode little-endian uint16 RGB565 framebuffer into a 24-bit RGB PNG."""
    mv = memoryview(fb_bytes).cast("H")
    raw = bytearray(height * (1 + width * 3))
    out_i = 0
    px_i = 0
    for _y in range(height):
        raw[out_i] = 0  # PNG filter type 0 (None)
        out_i += 1
        for _x in range(width):
            v = mv[px_i]
            px_i += 1
            r5 = (v >> 11) & 0x1F
            g6 = (v >> 5) & 0x3F
            b5 = v & 0x1F
            raw[out_i] = (r5 << 3) | (r5 >> 2)
            raw[out_i + 1] = (g6 << 2) | (g6 >> 4)
            raw[out_i + 2] = (b5 << 3) | (b5 >> 2)
            out_i += 3

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    compressed = zlib.compress(bytes(raw), level=6)
    return (
        b"\x89PNG\r\n\x1a\n"
        + _png_chunk(b"IHDR", ihdr)
        + _png_chunk(b"IDAT", compressed)
        + _png_chunk(b"IEND", b"")
    )


def fnv1a_64_hex(data: bytes) -> str:
    h = 0xCBF29CE484222325
    for b in data:
        h ^= b
        h = (h * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return f"{h:016x}"


try:
    _LIBSYSTEM = ctypes.CDLL("/usr/lib/libSystem.B.dylib")
    _MEM_BARRIER = _LIBSYSTEM.OSMemoryBarrier
    _MEM_BARRIER.argtypes = []
    _MEM_BARRIER.restype = None
except OSError:
    _MEM_BARRIER = None


def _memory_barrier() -> None:
    if _MEM_BARRIER is not None:
        _MEM_BARRIER()


class ShmView:
    """Memory-mapped view over a CardputerShm file."""

    def __init__(self, path: Path, fd_file, mm: mmap.mmap, struct_view: CardputerShmC):
        self.path = path
        self._file = fd_file
        self._mm = mm
        self.raw = struct_view
        self._radio_tx_rem = bytearray()

    @classmethod
    def open_or_create(cls, path: str | Path, create: bool = False, profile: int = CARDPUTER_PROFILE_ADV) -> "ShmView":
        p = Path(path)
        if create:
            p.parent.mkdir(parents=True, exist_ok=True)
            f = p.open("w+b")
            f.truncate(SHM_BYTE_SIZE)
            f.flush()
        else:
            f = p.open("r+b")
        mm = mmap.mmap(f.fileno(), SHM_BYTE_SIZE, access=mmap.ACCESS_WRITE)
        view = CardputerShmC.from_buffer(mm)
        if create:
            ctypes.memset(ctypes.addressof(view), 0, SHM_BYTE_SIZE)
            view.magic = CARDPUTER_SHM_MAGIC
            view.version = CARDPUTER_SHM_VERSION
            view.width = CARDPUTER_FB_WIDTH
            view.height = CARDPUTER_FB_HEIGHT
            view.profile = profile
            view.battery_mv = 4120
            view.backlight = 255
        elif view.magic != CARDPUTER_SHM_MAGIC:
            mm.close()
            f.close()
            raise ValueError(f"Invalid CardputerShm magic: 0x{view.magic:08x}")
        return cls(p, f, mm, view)

    @property
    def magic(self) -> int:
        return int(self.raw.magic)

    def framebuffer_ctypes_ptr(self):
        return ctypes.cast(self.raw.fb_rgb565, ctypes.POINTER(ctypes.c_uint16))

    def framebuffer_bytes(self) -> bytes:
        return bytes(self.raw.fb_rgb565)

    def read_png_bytes(self) -> bytes:
        return rgb565_to_png(self.framebuffer_bytes(), int(self.raw.width), int(self.raw.height))

    def frame_hash(self) -> str:
        # Use zlib.crc32 + fnv1a over framebuffer bytes for fast 64-bit collision-free digest
        fb = self.framebuffer_bytes()
        c1 = zlib.crc32(fb) & 0xFFFFFFFF
        c2 = zlib.adler32(fb) & 0xFFFFFFFF
        return f"{c1:08x}{c2:08x}"

    @staticmethod
    def _ring_write(ring, payload: bytes) -> int:
        cap = ring._cap
        h = int(ring.head)
        t = int(ring.tail)
        _memory_barrier()
        used = (h - t) & 0xFFFFFFFF
        avail = (cap - used) if used < cap else 0
        n = min(len(payload), avail)
        for i in range(n):
            ring.data[(h + i) & (cap - 1)] = payload[i]
        _memory_barrier()
        ring.head = (h + n) & 0xFFFFFFFF
        return n

    @staticmethod
    def _ring_read(ring, max_bytes: int = 65536) -> bytes:
        cap = ring._cap
        h = int(ring.head)
        _memory_barrier()
        t = int(ring.tail)
        avail = (h - t) & 0xFFFFFFFF
        if avail > cap:
            t = (h - cap) & 0xFFFFFFFF
            avail = cap
        n = min(max_bytes, avail)
        out = bytes(ring.data[(t + i) & (cap - 1)] for i in range(n))
        _memory_barrier()
        ring.tail = (t + n) & 0xFFFFFFFF
        return out

    def push_key_event(self, raw_code: int, pressed: bool) -> bool:
        ev = (raw_code & 0x7F) | (0x80 if pressed else 0x00)
        return self._ring_write(self.raw.key_ring, bytes([ev])) == 1

    def pop_key_event(self) -> tuple[int, bool] | None:
        b = self._ring_read(self.raw.key_ring, 1)
        if not b:
            return None
        v = b[0]
        return (v & 0x7F, bool(v & 0x80))

    def drain_serial_tx(self) -> bytes:
        return self._ring_read(self.raw.serial_tx_ring)

    def push_serial_rx(self, data: bytes) -> int:
        return self._ring_write(self.raw.serial_rx_ring, data)

    def push_gps_rx(self, data: bytes) -> int:
        return self._ring_write(self.raw.gps_rx_ring, data)

    def drain_text_events(self) -> bytes:
        return self._ring_read(self.raw.text_ring)

    def push_radio_packet(self, kind: int, payload: bytes) -> bool:
        frame = struct.pack("<HB", len(payload) + 1, kind & 0xFF) + payload
        return self._ring_write(self.raw.radio_rx_ring, frame) == len(frame)

    def drain_radio_tx_packets(self) -> list[tuple[int, bytes]]:
        chunk = self._ring_read(self.raw.radio_tx_ring)
        if chunk:
            self._radio_tx_rem.extend(chunk)
        raw = bytes(self._radio_tx_rem)
        out: list[tuple[int, bytes]] = []
        pos = 0
        while pos + 3 <= len(raw):
            plen = struct.unpack("<H", raw[pos : pos + 2])[0]
            if plen < 1:
                pos += 2
                continue
            if pos + 2 + plen > len(raw):
                break
            kind = raw[pos + 2]
            body = raw[pos + 3 : pos + 2 + plen]
            out.append((kind, body))
            pos += 2 + plen
        if pos > 0:
            del self._radio_tx_rem[:pos]
        return out

    def close(self) -> None:
        self.raw = None
        if self._mm is not None:
            self._mm.close()
            self._mm = None
        if self._file is not None:
            self._file.close()
            self._file = None
