// keys.ts - from the browser's keyboard to the Atari's.
//
// The numbers are the simulator's keyboard matrix keys (AKEY_* in src/blocks/atari800/atari800.h).

export const AKEY = {
  ESC: 1, BACKSPACE: 14, BREAK: 15, TAB: 16, MINUS: 27, EQUAL: 28, RETURN: 29, CTRL: 30,
  PLUS: 41, ASTERISK: 42, CAPS: 43, LSHIFT: 44, ATARI: 55, SPACE: 57,
} as const;

// Keys that are the same key on both keyboards, whatever character they would type.
const NAMED: Record<string, number> = {
  Enter: AKEY.RETURN, NumpadEnter: AKEY.RETURN, Escape: AKEY.ESC, Backspace: AKEY.BACKSPACE,
  Tab: AKEY.TAB, CapsLock: AKEY.CAPS, ControlLeft: AKEY.CTRL, ControlRight: AKEY.CTRL,
  F1: AKEY.BREAK, Pause: AKEY.BREAK, Space: AKEY.SPACE,
};

// The arrow keys are the Atari's cursor keys: CTRL with - = + *.
const ARROWS: Record<string, number> = {
  ArrowUp: AKEY.MINUS, ArrowDown: AKEY.EQUAL, ArrowLeft: AKEY.PLUS, ArrowRight: AKEY.ASTERISK,
};

// With CTRL held the browser no longer says which character a key types, so these go by place.
const BY_PLACE: Record<string, number> = {
  KeyA: 31, KeyB: 49, KeyC: 47, KeyD: 33, KeyE: 19, KeyF: 34, KeyG: 35, KeyH: 36, KeyI: 24,
  KeyJ: 37, KeyK: 38, KeyL: 39, KeyM: 51, KeyN: 50, KeyO: 25, KeyP: 26, KeyQ: 17, KeyR: 20,
  KeyS: 32, KeyT: 21, KeyU: 23, KeyV: 48, KeyW: 18, KeyX: 46, KeyY: 22, KeyZ: 45,
  Digit1: 2, Digit2: 3, Digit3: 4, Digit4: 5, Digit5: 6, Digit6: 7, Digit7: 8, Digit8: 9,
  Digit9: 10, Digit0: 11, Minus: 27, Equal: 28, Semicolon: 40, Quote: 41, Backslash: 42,
  Comma: 52, Period: 53, Slash: 54, BracketLeft: 12, BracketRight: 13, Backquote: 55,
};

// Console keys: F2 START, F3 SELECT, F4 OPTION, F5 RESET (the simulator's switch numbers).
export const CONSOLE_KEYS: Record<string, number> = { F2: 1, F3: 2, F4: 3, F5: 0 };

export type KeyStroke = number[];   // the Atari keys one browser key holds down, in pressing order

/** The Atari keys for a browser key going down, or null when it is not an Atari key. */
export function strokeFor(e: { code: string; key: string; ctrlKey: boolean; shiftKey: boolean },
                          chars: Record<string, number>): KeyStroke | null {
  if (e.code in ARROWS) return [AKEY.CTRL, ARROWS[e.code]];
  if (e.code in NAMED) return e.shiftKey && e.code !== "ControlLeft" && e.code !== "ControlRight"
    ? [AKEY.LSHIFT, NAMED[e.code]] : [NAMED[e.code]];
  if (e.ctrlKey && e.code in BY_PLACE) return e.shiftKey ? [AKEY.LSHIFT, BY_PLACE[e.code]] : [BY_PLACE[e.code]];
  if (e.key.length === 1) {
    const k = chars[e.key];
    if (!k) return null;
    return k & 256 ? [AKEY.LSHIFT, k & 255] : [k & 255];
  }
  return null;
}
