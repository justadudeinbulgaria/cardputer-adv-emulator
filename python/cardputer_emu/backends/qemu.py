"""Patched Espressif QEMU (`esp32s3`) low-level emulator backend."""

from __future__ import annotations

import functools
import os
import re
import subprocess
import threading
import time
from pathlib import Path

from cardputer_emu.backends.base import EmulatorBackend
from cardputer_emu.crash import CrashReport, crash_from_exit_code, symbolicate_xtensa_backtrace
from cardputer_emu.flash import build_fat32_sd_image, build_flash_8mb
from cardputer_emu.shm import CARDPUTER_FB_HEIGHT, CARDPUTER_FB_WIDTH, ShmView


def emu_root() -> Path:
    return Path(__file__).resolve().parents[3]


def repo_root() -> Path:
    env_dir = os.environ.get("BRUCEMOD_FIRMWARE_DIR")
    if env_dir:
        return Path(env_dir).expanduser().resolve()
    parent = emu_root().parent
    for name in ("brucemod-alpha-main", "brucemod-cardputer-adv"):
        cand = parent / name
        if cand.exists():
            return cand.resolve()
    return (parent / "brucemod-cardputer-adv").resolve()


def default_qemu_binary() -> Path:
    return emu_root() / "build" / "qemu" / "qemu-system-xtensa"


def default_rom_datadir() -> Path:
    return emu_root() / "build" / "qemu-src" / "pc-bios"


def default_cardputer_bin() -> Path:
    qfw = emu_root() / "build" / "qemu-fw" / "Bruce-m5stack-cardputer-qemu.bin"
    if qfw.exists():
        return qfw
    web_dist = emu_root() / "web" / "dist" / "Bruce-m5stack-cardputer.bin"
    if web_dist.exists():
        return web_dist
    root = repo_root()
    pio_qemu = root / ".pio" / "build" / "m5stack-cardputer-qemu" / "firmware.bin"
    if pio_qemu.exists():
        return pio_qemu
    pio_hw = root / ".pio" / "build" / "m5stack-cardputer" / "firmware.bin"
    if pio_hw.exists():
        return pio_hw
    return root / "Bruce-m5stack-cardputer.bin"


def guess_elf_for_bin(bin_path: Path) -> Path | None:
    sibling = bin_path.with_suffix(".elf")
    if sibling.exists():
        return sibling
    sibling_fw = bin_path.parent / "firmware.elf"
    if sibling_fw.exists():
        return sibling_fw
    qfw_elf = emu_root() / "build" / "qemu-fw" / "firmware.elf"
    if qfw_elf.exists():
        return qfw_elf
    root = repo_root()
    for env_name in ("m5stack-cardputer-qemu", "m5stack-cardputer"):
        cand = root / ".pio" / "build" / env_name / "firmware.elf"
        if cand.exists():
            return cand
    return None


@functools.lru_cache(maxsize=1)
def _load_tft_espi_fonts():
    """Parse exact Font 1 (glcdfont.c 5x7) and Font 2 (Font16.c 16px) bitmaps."""
    bundled = emu_root() / "common" / "fonts"
    fonts_dir = bundled if (bundled / "glcdfont.c").exists() else (repo_root() / "lib" / "TFT_eSPI" / "Fonts")

    # 1. Font 1: 5 bytes/char column-major (bit 0 = top row, bit 6 = row 6)
    glcd_src = (fonts_dir / "glcdfont.c").read_text(encoding="utf-8", errors="ignore")
    body = glcd_src.split("font[]", 1)[1].split("{", 1)[1].split("};", 1)[0]
    body_no_comments = re.sub(r"//[^\n]*", "", body)
    glcd_bytes = [int(tok, 16) for tok in re.findall(r"0x[0-9a-fA-F]{2}", body_no_comments)]

    font1_glyphs: dict[int, tuple[tuple[int, int, int, int, int], bool]] = {}
    for code in range(32, 127):
        cols = tuple(glcd_bytes[code * 5 : code * 5 + 5])
        if len(cols) == 5:
            non_empty = any(c != 0 for c in cols)
            font1_glyphs[code] = (cols, non_empty)

    # 2. Font 2 (Font16.c): proportional width table widtbl_f16 + 16-row MSB-left chr_f16_XX
    f16_src = (fonts_dir / "Font16.c").read_text(encoding="utf-8", errors="ignore")
    # Strip inactive #else branches (TFT_ESPI_FONT2_DOLLAR & TFT_ESPI_GRAVE_IS_DEGREE are both defined)
    f16_clean = re.sub(r"#else.*?#endif", "", f16_src, flags=re.DOTALL)
    f16_clean = re.sub(r"//[^\n]*", "", f16_clean)

    wid_part = f16_clean.split("widtbl_f16", 1)[1].split("{", 1)[1].split("};", 1)[0]
    widths = [int(x) for x in re.findall(r"\d+", wid_part)]

    font2_glyphs: dict[int, tuple[int, tuple[int, ...], bool]] = {}
    for code in range(32, 127):
        m = re.search(rf"chr_f16_{code:02X}\s*\[\s*16\s*\]\s*=\s*\{{([^}}]+)\}}", f16_clean)
        if not m:
            continue
        rows = tuple(int(tok, 16) for tok in re.findall(r"0x[0-9a-fA-F]{2}", m.group(1)))
        if len(rows) == 16 and (code - 32) < len(widths):
            w = widths[code - 32]
            font2_glyphs[code] = (w, rows, any(r != 0 for r in rows))

    return font1_glyphs, font2_glyphs


def _scan_font1_scale(
    mv,
    width: int,
    height: int,
    scale: int,
    font1_glyphs: dict[int, tuple[tuple[int, int, int, int, int], bool]],
) -> list[str]:
    cell_w = 6 * scale
    cell_h = 8 * scale
    results: list[str] = []
    non_space_codes = [c for c, (_cols, ne) in font1_glyphs.items() if ne]

    def match_char_at(x0: int, y0: int, cols: tuple[int, int, int, int, int]) -> tuple[int, int] | None:
        fg = -1
        bg = -1
        for cx in range(6):
            col_bits = cols[cx] if cx < 5 else 0
            px_base = x0 + cx * scale
            for cy in range(8):
                bit_on = ((col_bits >> cy) & 1) != 0
                py_base = y0 + cy * scale
                sample = mv[py_base * width + px_base]
                # Check uniform scale block
                if scale > 1:
                    for sy in range(scale):
                        row_off = (py_base + sy) * width + px_base
                        for sx in range(scale):
                            if mv[row_off + sx] != sample:
                                return None
                if bit_on:
                    if fg == -1:
                        fg = sample
                        if bg != -1 and fg == bg:
                            return None
                    elif sample != fg:
                        return None
                else:
                    if bg == -1:
                        bg = sample
                        if fg != -1 and fg == bg:
                            return None
                    elif sample != bg:
                        return None
        if fg == -1 or bg == -1 or fg == bg:
            return None
        return fg, bg

    def is_blank_space(x0: int, y0: int, bg: int) -> bool:
        for py in range(y0, y0 + cell_h):
            row_off = py * width
            for px in range(x0, x0 + cell_w):
                if mv[row_off + px] != bg:
                    return False
        return True

    covered: set[tuple[int, int]] = set()
    max_y = height - cell_h
    max_x = width - cell_w
    for y0 in range(0, max_y + 1):
        x = 0
        while x <= max_x:
            if (x, y0) in covered:
                x += 1
                continue
            # Quick uniformity check on top-left scale block & contrast inside cell
            first_px = mv[y0 * width + x]
            has_contrast = False
            for dy in (0, 3 * scale, 6 * scale):
                roff = (y0 + dy) * width + x
                for dx in (0, 2 * scale, 4 * scale):
                    if mv[roff + dx] != first_px:
                        has_contrast = True
                        break
                if has_contrast:
                    break
            if not has_contrast:
                x += 1
                continue

            matched_code = None
            fg_bg = None
            for code in non_space_codes:
                cols, _ = font1_glyphs[code]
                res = match_char_at(x, y0, cols)
                if res is not None:
                    matched_code = code
                    fg_bg = res
                    break

            if matched_code is None or fg_bg is None:
                x += 1
                continue

            fg, bg = fg_bg
            chars = [chr(matched_code)]
            cur_x = x + cell_w
            trailing_spaces = 0
            while cur_x <= max_x and trailing_spaces <= 2:
                next_code = None
                for code in non_space_codes:
                    cols, _ = font1_glyphs[code]
                    res = match_char_at(cur_x, y0, cols)
                    if res == (fg, bg):
                        next_code = code
                        break
                if next_code is not None:
                    chars.append(chr(next_code))
                    trailing_spaces = 0
                    cur_x += cell_w
                elif is_blank_space(cur_x, y0, bg):
                    chars.append(" ")
                    trailing_spaces += 1
                    cur_x += cell_w
                else:
                    break

            text = "".join(chars).strip()
            if len(text) >= 2:
                results.append(text)
                for cx_mark in range(x, cur_x):
                    for cy_mark in range(y0, y0 + cell_h):
                        covered.add((cx_mark, cy_mark))
                x = cur_x
            else:
                x += 1

    return results


def _scan_font2(
    mv,
    width: int,
    height: int,
    font2_glyphs: dict[int, tuple[int, tuple[int, ...], bool]],
) -> list[str]:
    cell_h = 16
    results: list[str] = []
    # Prefer wider / denser glyphs first so narrow punctuation like '!' or 'I' doesn't false-match inside wider glyphs
    non_space = sorted(
        [(c, w, rows) for c, (w, rows, ne) in font2_glyphs.items() if ne],
        key=lambda item: (-item[1], -sum(bin(r).count("1") for r in item[2])),
    )
    space_w = font2_glyphs.get(32, (6, (), False))[0]

    def match_f2_at(x0: int, y0: int, w: int, rows: tuple[int, ...]) -> tuple[int, int] | None:
        if x0 + w > width:
            return None
        fg = -1
        bg = -1
        for ry in range(16):
            rbyte = rows[ry]
            roff = (y0 + ry) * width + x0
            for rx in range(w):
                bit_on = ((rbyte >> (7 - rx)) & 1) != 0 if rx < 8 else False
                px = mv[roff + rx]
                if bit_on:
                    if fg == -1:
                        fg = px
                        if bg != -1 and fg == bg:
                            return None
                    elif px != fg:
                        return None
                else:
                    if bg == -1:
                        bg = px
                        if fg != -1 and fg == bg:
                            return None
                    elif px != bg:
                        return None
        if fg == -1 or bg == -1 or fg == bg:
            return None
        return fg, bg

    def is_space_f2(x0: int, y0: int, bg: int) -> bool:
        if x0 + space_w > width:
            return False
        for ry in range(16):
            roff = (y0 + ry) * width + x0
            for rx in range(space_w):
                if mv[roff + rx] != bg:
                    return False
        return True

    covered: set[tuple[int, int]] = set()
    for y0 in range(0, height - cell_h + 1):
        x = 0
        while x <= width - 3:
            if (x, y0) in covered:
                x += 1
                continue
            p0 = mv[y0 * width + x]
            # Fast contrast probe in 8x16 box
            contrast = False
            for ry in (3, 6, 9, 12):
                roff = (y0 + ry) * width + x
                for rx in range(min(8, width - x)):
                    if mv[roff + rx] != p0:
                        contrast = True
                        break
                if contrast:
                    break
            if not contrast:
                x += 1
                continue

            matched = None
            fg_bg = None
            matched_w = 0
            for code, w, rows in non_space:
                res = match_f2_at(x, y0, w, rows)
                if res is not None:
                    matched = code
                    fg_bg = res
                    matched_w = w
                    break
            if matched is None or fg_bg is None:
                x += 1
                continue

            fg, bg = fg_bg
            chars = [chr(matched)]
            cur_x = x + matched_w
            spaces = 0
            while cur_x <= width - 3 and spaces <= 2:
                nxt = None
                nxt_w = 0
                for code, w, rows in non_space:
                    if match_f2_at(cur_x, y0, w, rows) == (fg, bg):
                        nxt = code
                        nxt_w = w
                        break
                if nxt is not None:
                    chars.append(chr(nxt))
                    cur_x += nxt_w
                    spaces = 0
                elif is_space_f2(cur_x, y0, bg):
                    chars.append(" ")
                    cur_x += space_w
                    spaces += 1
                else:
                    break

            text = "".join(chars).strip()
            if len(text) >= 2:
                results.append(text)
                for cx_mark in range(x, cur_x):
                    for cy_mark in range(y0, y0 + cell_h):
                        covered.add((cx_mark, cy_mark))
                x = cur_x
            else:
                x += 1

    return results


def scan_framebuffer_visible_text(fb_bytes: bytes, width: int = CARDPUTER_FB_WIDTH, height: int = CARDPUTER_FB_HEIGHT) -> list[str]:
    """Extract rendered TFT_eSPI Font 1 (scales 1..3) and Font 2 strings from RGB565 pixels."""
    if len(fb_bytes) < width * height * 2:
        return []
    mv = memoryview(fb_bytes).cast("H")
    # Fast blank-screen exit
    first = mv[0]
    if all(px == first for px in mv[::19]):
        if all(px == first for px in mv):
            return []

    font1_glyphs, font2_glyphs = _load_tft_espi_fonts()
    out: list[str] = []
    for s in _scan_font2(mv, width, height, font2_glyphs):
        if s not in out:
            out.append(s)
    for scale in (2, 3, 1):
        for s in _scan_font1_scale(mv, width, height, scale, font1_glyphs):
            if s not in out:
                out.append(s)
    return out


class QemuBackend(EmulatorBackend):
    def __init__(self, config, shm: ShmView):
        super().__init__(config, shm)
        self._proc: subprocess.Popen | None = None
        self._stdout_thread: threading.Thread | None = None
        self._stderr_thread: threading.Thread | None = None
        self._uart0_chunks: list[str] = []
        self._stderr_chunks: list[str] = []
        self._crash_report: CrashReport | None = None
        self._stopping = False

        self.session_dir = Path(self.config.session_dir)
        self.flash_path = self.session_dir / "qemu_flash_8mb.bin"
        self.sd_img_path = self.session_dir / "qemu_sd_64mb.img"
        self.elf_path: Path | None = None

        self._cached_frame_hash: str = ""
        self._cached_visible_text: list[str] = []

    def _prepare_storage(self, fw_bin: Path) -> Path | None:
        if self.config.fresh_flash or not self.flash_path.exists():
            build_flash_8mb(fw_bin, self.flash_path)

        if self.config.no_sd:
            return None

        if self.config.sd_path:
            sd_src = Path(self.config.sd_path)
            if sd_src.is_dir():
                if self.config.fresh_flash or not self.sd_img_path.exists():
                    build_fat32_sd_image(self.sd_img_path, size_mb=64, seed_dir=sd_src)
                return self.sd_img_path
            if sd_src.exists():
                return sd_src
            return build_fat32_sd_image(sd_src, size_mb=64)

        if self.config.fresh_flash or not self.sd_img_path.exists():
            build_fat32_sd_image(self.sd_img_path, size_mb=64)
        return self.sd_img_path

    def start(self) -> None:
        qemu_exe = default_qemu_binary()
        if not qemu_exe.exists():
            raise FileNotFoundError(
                f"Patched Espressif QEMU not found at {qemu_exe}. Run `bash tools/cardputer-emu/qemu/build_qemu.sh` first."
            )

        fw_bin = Path(self.config.firmware_bin) if self.config.firmware_bin else default_cardputer_bin()
        if not fw_bin.exists():
            raise FileNotFoundError(f"Firmware binary not found: {fw_bin}")
        self.elf_path = Path(self.config.elf_path) if self.config.elf_path else guess_elf_for_bin(fw_bin)

        sd_file = self._prepare_storage(fw_bin)

        cmd = [
            str(qemu_exe),
            "-L",
            str(default_rom_datadir()),
            "-machine",
            "esp32s3",
            "-m",
            "0",  # StampS3 on Cardputer ADV has 0 MB PSRAM
            "-nographic",
            "-monitor",
            "none",
            "-no-reboot",
            "-serial",
            "stdio",
            "-drive",
            f"file={self.flash_path},if=mtd,format=raw",
        ]
        if sd_file is not None:
            cmd.extend(["-drive", f"file={sd_file},if=sd,format=raw"])

        env = os.environ.copy()
        env["CARDPUTER_SHM_PATH"] = str(self.shm.path)
        env["CARDPUTER_PROFILE"] = self.config.profile

        self._stopping = False
        self._crash_report = None
        self._uart0_chunks.clear()
        self._stderr_chunks.clear()
        self._cached_frame_hash = ""
        self._cached_visible_text = []

        self._proc = subprocess.Popen(
            cmd,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            env=env,
        )
        self._stdout_thread = threading.Thread(target=self._pump_uart0_stdout, daemon=True)
        self._stdout_thread.start()
        self._stderr_thread = threading.Thread(target=self._read_stderr, daemon=True)
        self._stderr_thread.start()

    def _pump_uart0_stdout(self) -> None:
        assert self._proc is not None and self._proc.stdout is not None
        fd = self._proc.stdout.fileno()
        while not self._stopping:
            try:
                chunk = os.read(fd, 1024)
            except OSError:
                break
            if not chunk:
                break
            self._uart0_chunks.append(chunk.decode("utf-8", errors="replace"))

    def _read_stderr(self) -> None:
        assert self._proc is not None and self._proc.stderr is not None
        for raw_line in self._proc.stderr:
            self._stderr_chunks.append(raw_line.decode("utf-8", errors="replace"))

    def stop(self) -> None:
        self._stopping = True
        if self._proc is not None and self._proc.poll() is None:
            self._proc.terminate()
            try:
                self._proc.wait(timeout=2.0)
            except subprocess.TimeoutExpired:
                self._proc.kill()
                self._proc.wait(timeout=1.0)
        if self._stdout_thread is not None:
            self._stdout_thread.join(timeout=0.5)
        if self._stderr_thread is not None:
            self._stderr_thread.join(timeout=0.5)
        self._proc = None

    def reset(self) -> None:
        # Soft-reset preserves existing flash & SD files unless fresh_flash was requested on start
        orig_fresh = self.config.fresh_flash
        self.config.fresh_flash = False
        try:
            self.stop()
            self.start()
        finally:
            self.config.fresh_flash = orig_fresh

    def is_alive(self) -> bool:
        return self._proc is not None and self._proc.poll() is None

    def extra_visible_text(self) -> list[str]:
        if self.shm.raw is None or int(self.shm.raw.frame_seq) == 0:
            return []
        cur_hash = self.shm.frame_hash()
        if cur_hash != self._cached_frame_hash:
            self._cached_frame_hash = cur_hash
            self._cached_visible_text = scan_framebuffer_visible_text(
                self.shm.framebuffer_bytes(),
                int(self.shm.raw.width),
                int(self.shm.raw.height),
            )
        return list(self._cached_visible_text)

    def poll_crash(self, serial_tail_text: str = "") -> CrashReport | None:
        if self._crash_report is not None:
            return self._crash_report
        if self._stopping or self._proc is None:
            return None

        # Detect live Guru Meditation / WDT backtrace in UART0/USB-CDC output even before QEMU exits
        combined_serial = (serial_tail_text + "\n" + "".join(self._uart0_chunks[-120:])).strip()
        if combined_serial and ("Guru Meditation Error:" in combined_serial or "Backtrace:" in combined_serial):
            rep = symbolicate_xtensa_backtrace(combined_serial, elf_path=self.elf_path, exit_code=self._proc.poll())
            if rep is not None:
                self._crash_report = rep
                return self._crash_report

        rc = self._proc.poll()
        if rc is None:
            return None
        if self._stderr_thread is not None:
            self._stderr_thread.join(timeout=0.5)
        stderr_text = "".join(self._stderr_chunks)
        self._crash_report = crash_from_exit_code(
            rc,
            stderr_text=stderr_text,
            serial_text=combined_serial,
            elf_path=self.elf_path,
        )
        return self._crash_report

    def diagnostics(self) -> dict:
        d = super().diagnostics()
        d["flash_path"] = str(self.flash_path)
        d["sd_img_path"] = None if self.config.no_sd else str(self.sd_img_path)
        d["elf_path"] = str(self.elf_path) if self.elf_path else None
        return d
