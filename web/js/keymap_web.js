/**
 * Cardputer ADV 4x14 TCA8418 Keyboard Matrix & PC Keyboard Translator.
 * Exact mirror of python/cardputer_emu/keymap.py and boards/m5stack-cardputer/interface.cpp.
 */

export const KEY_MATRIX_4X14 = [
  [
    ["`", "~", "ESC"],
    ["1", "!"],
    ["2", "@"],
    ["3", "#"],
    ["4", "$"],
    ["5", "%"],
    ["6", "^"],
    ["7", "&"],
    ["8", "*"],
    ["9", "("],
    ["0", ")"],
    ["-", "_"],
    ["=", "+"],
    ["<backspace>", "<backspace>", "DEL"],
  ],
  [
    ["<tab>", "<tab>", "TAB"],
    ["q", "Q"],
    ["w", "W"],
    ["e", "E"],
    ["r", "R"],
    ["t", "T"],
    ["y", "Y"],
    ["u", "U"],
    ["i", "I"],
    ["o", "O"],
    ["p", "P"],
    ["[", "{"],
    ["]", "}"],
    ["\\", "|"],
  ],
  [
    ["<fn>", "<fn>", "FN"],
    ["<shift>", "<shift>", "Aa"],
    ["a", "A"],
    ["s", "S"],
    ["d", "D"],
    ["f", "F"],
    ["g", "G"],
    ["h", "H"],
    ["j", "J"],
    ["k", "K"],
    ["l", "L"],
    [";", ":", "▲"],
    ["'", '"'],
    ["<enter>", "<enter>", "OK"],
  ],
  [
    ["<ctrl>", "<ctrl>", "CTL"],
    ["<opt>", "<opt>", "OPT"],
    ["<alt>", "<alt>", "ALT"],
    ["z", "Z"],
    ["x", "X"],
    ["c", "C"],
    ["v", "V"],
    ["b", "B"],
    ["n", "N"],
    ["m", "M"],
    [",", "<", "◀"],
    [".", ">", "▼"],
    ["/", "?", "▶"],
    [" ", " ", "SPACE"],
  ],
];

export const NAMED_KEY_COORDS = {
  grave: [0, 0],
  esc: [0, 0],
  escape: [0, 0],
  backspace: [0, 13],
  del: [0, 13],
  delete: [0, 13],
  tab: [1, 0],
  fn: [2, 0],
  shift: [2, 1],
  enter: [2, 13],
  return: [2, 13],
  ok: [2, 13],
  ctrl: [3, 0],
  control: [3, 0],
  opt: [3, 1],
  gui: [3, 1],
  alt: [3, 2],
  space: [3, 13],
  up: [2, 11],
  down: [3, 11],
  left: [3, 10],
  right: [3, 12],
};

const FIRST_CHAR_MAP = new Map();
const SECOND_CHAR_MAP = new Map();

KEY_MATRIX_4X14.forEach((row, r) => {
  row.forEach(([v1, v2], c) => {
    if (v1.length === 1) FIRST_CHAR_MAP.set(v1, [r, c]);
    if (v2.length === 1 && v2 !== v1) SECOND_CHAR_MAP.set(v2, [r, c]);
  });
});

export function matrixToTcaRaw(row, col) {
  if (row < 0 || row >= 4 || col < 0 || col >= 14) {
    throw new RangeError(`Invalid Cardputer matrix coords (${row}, ${col})`);
  }
  const t = col >> 1;
  const u0 = ((col & 1) << 2) | (row & 0x03);
  return t * 10 + (u0 + 1);
}

export function keyNameToCoord(name) {
  if (name.length === 1) {
    if (name === "\n" || name === "\r") return { coord: NAMED_KEY_COORDS.enter, shift: false };
    if (name === "\t") return { coord: NAMED_KEY_COORDS.tab, shift: false };
    if (name === "\b") return { coord: NAMED_KEY_COORDS.backspace, shift: false };
    if (FIRST_CHAR_MAP.has(name)) return { coord: FIRST_CHAR_MAP.get(name), shift: false };
    if (SECOND_CHAR_MAP.has(name)) return { coord: SECOND_CHAR_MAP.get(name), shift: true };
  }
  const low = String(name).trim().toLowerCase();
  if (Object.prototype.hasOwnProperty.call(NAMED_KEY_COORDS, low)) {
    return { coord: NAMED_KEY_COORDS[low], shift: false };
  }
  return null;
}

export function keyNameToEvents(name) {
  const hit = keyNameToCoord(name);
  if (!hit) return [];
  const raw = matrixToTcaRaw(hit.coord[0], hit.coord[1]);
  if (!hit.shift) {
    return [
      [raw, true],
      [raw, false],
    ];
  }
  const shiftRaw = matrixToTcaRaw(2, 1);
  return [
    [shiftRaw, true],
    [raw, true],
    [raw, false],
    [shiftRaw, false],
  ];
}

export function domKeyEventToCardputerCoords(e) {
  // Map PC Arrow keys and Escape directly to Cardputer navigation keys (; . , / `)
  switch (e.key) {
    case "ArrowUp":
      return [2, 11];
    case "ArrowDown":
      return [3, 11];
    case "ArrowLeft":
      return [3, 10];
    case "ArrowRight":
      return [3, 12];
    case "Escape":
      return [0, 0];
    case "Enter":
      return [2, 13];
    case "Backspace":
      return [0, 13];
    case "Tab":
      return [1, 0];
    case "Shift":
      return [2, 1];
    case "Control":
      return [3, 0];
    case "Alt":
      return [3, 2];
    case "Meta":
      return [3, 1]; // Opt
    case "F1":
      return [2, 0]; // PC F1 -> Cardputer Fn
    default:
      break;
  }
  if (e.key && e.key.length === 1) {
    const ch = e.key.toLowerCase();
    if (FIRST_CHAR_MAP.has(ch)) return FIRST_CHAR_MAP.get(ch);
    if (SECOND_CHAR_MAP.has(e.key)) return SECOND_CHAR_MAP.get(e.key);
  }
  return null;
}
