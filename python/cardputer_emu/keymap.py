"""Cardputer 4x14 keyboard matrix and TI TCA8418 raw event translator.

Matches:
- lib/utility/Keyboard.h (_key_value_map[4][14])
- boards/m5stack-cardputer/interface.cpp (mapRawKeyToPhysical)
"""

from __future__ import annotations

# Each entry is (value_first, value_second) matching _key_value_map[4][14]
KEY_MATRIX_4X14: tuple[tuple[tuple[str, str], ...], ...] = (
    (
        ("`", "~"),
        ("1", "!"),
        ("2", "@"),
        ("3", "#"),
        ("4", "$"),
        ("5", "%"),
        ("6", "^"),
        ("7", "&"),
        ("8", "*"),
        ("9", "("),
        ("0", ")"),
        ("-", "_"),
        ("=", "+"),
        ("<backspace>", "<backspace>"),
    ),
    (
        ("<tab>", "<tab>"),
        ("q", "Q"),
        ("w", "W"),
        ("e", "E"),
        ("r", "R"),
        ("t", "T"),
        ("y", "Y"),
        ("u", "U"),
        ("i", "I"),
        ("o", "O"),
        ("p", "P"),
        ("[", "{"),
        ("]", "}"),
        ("\\", "|"),
    ),
    (
        ("<fn>", "<fn>"),
        ("<shift>", "<shift>"),
        ("a", "A"),
        ("s", "S"),
        ("d", "D"),
        ("f", "F"),
        ("g", "G"),
        ("h", "H"),
        ("j", "J"),
        ("k", "K"),
        ("l", "L"),
        (";", ":"),
        ("'", '"'),
        ("<enter>", "<enter>"),
    ),
    (
        ("<ctrl>", "<ctrl>"),
        ("<opt>", "<opt>"),
        ("<alt>", "<alt>"),
        ("z", "Z"),
        ("x", "X"),
        ("c", "C"),
        ("v", "V"),
        ("b", "B"),
        ("n", "N"),
        ("m", "M"),
        (",", "<"),
        (".", ">"),
        ("/", "?"),
        (" ", " "),
    ),
)

NAMED_KEY_COORDS: dict[str, tuple[int, int]] = {
    "grave": (0, 0),
    "esc": (0, 0),
    "escape": (0, 0),
    "backspace": (0, 13),
    "del": (0, 13),
    "delete": (0, 13),
    "tab": (1, 0),
    "fn": (2, 0),
    "shift": (2, 1),
    "enter": (2, 13),
    "return": (2, 13),
    "ok": (2, 13),
    "ctrl": (3, 0),
    "control": (3, 0),
    "opt": (3, 1),
    "gui": (3, 1),
    "alt": (3, 2),
    "space": (3, 13),
    # Cardputer directional aliases (; = up, . = down, , = left, / = right)
    "up": (2, 11),
    "down": (3, 11),
    "left": (3, 10),
    "right": (3, 12),
}

_FIRST_CHAR_MAP: dict[str, tuple[int, int]] = {}
_SECOND_CHAR_MAP: dict[str, tuple[int, int]] = {}
for _r, _row in enumerate(KEY_MATRIX_4X14):
    for _c, (_v1, _v2) in enumerate(_row):
        if len(_v1) == 1:
            _FIRST_CHAR_MAP[_v1] = (_r, _c)
        if len(_v2) == 1 and _v2 != _v1:
            _SECOND_CHAR_MAP[_v2] = (_r, _c)


def matrix_to_tca_raw(row: int, col: int) -> int:
    """Inverse of boards/m5stack-cardputer/interface.cpp:mapRawKeyToPhysical."""
    if not (0 <= row < 4 and 0 <= col < 14):
        raise ValueError(f"Invalid Cardputer matrix coordinates: ({row}, {col})")
    t = col >> 1
    u0 = ((col & 1) << 2) | (row & 0x03)
    return (t * 10) + (u0 + 1)


def key_name_to_coord(name: str) -> tuple[tuple[int, int], bool]:
    """Return ((row, col), needs_shift) for a named key or single character."""
    if len(name) == 1:
        if name == "\n" or name == "\r":
            return NAMED_KEY_COORDS["enter"], False
        if name == "\t":
            return NAMED_KEY_COORDS["tab"], False
        if name == "\b":
            return NAMED_KEY_COORDS["backspace"], False
        if name in _FIRST_CHAR_MAP:
            return _FIRST_CHAR_MAP[name], False
        if name in _SECOND_CHAR_MAP:
            return _SECOND_CHAR_MAP[name], True
        raise KeyError(f"Unsupported Cardputer character: {name!r}")

    lowered = name.strip().lower()
    if lowered in NAMED_KEY_COORDS:
        return NAMED_KEY_COORDS[lowered], False
    raise KeyError(f"Unknown Cardputer key name: {name!r}")


def key_name_to_events(name: str) -> list[tuple[int, bool]]:
    """Convert a key name or character into [(tca_raw_code, pressed), ...]."""
    (row, col), needs_shift = key_name_to_coord(name)
    raw = matrix_to_tca_raw(row, col)
    if not needs_shift:
        return [(raw, True), (raw, False)]
    shift_raw = matrix_to_tca_raw(*NAMED_KEY_COORDS["shift"])
    return [(shift_raw, True), (raw, True), (raw, False), (shift_raw, False)]


def combo_to_events(names: list[str] | tuple[str, ...]) -> list[tuple[int, bool]]:
    """Hold all keys in `names` in order, then release in reverse order."""
    if not names:
        return []
    raws = [matrix_to_tca_raw(*key_name_to_coord(n)[0]) for n in names]
    events = [(r, True) for r in raws]
    events.extend((r, False) for r in reversed(raws))
    return events


def text_to_events(text: str) -> list[tuple[int, bool]]:
    """Expand an arbitrary ASCII string into TCA8418 press/release events."""
    out: list[tuple[int, bool]] = []
    for ch in text:
        out.extend(key_name_to_events(ch))
    return out
