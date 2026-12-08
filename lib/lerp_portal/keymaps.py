"""Keyboard trigger parsing, keysym/evdev maps, and Hyprland chord helpers."""

from __future__ import annotations

import hashlib
import re

MOD_MAP = {
    "ctrl": ("CTRL", "CTRL", "Ctrl"),
    "control": ("CTRL", "CTRL", "Ctrl"),
    "primary": ("CTRL", "CTRL", "Ctrl"),
    "alt": ("ALT", "ALT", "Alt"),
    "mod1": ("ALT", "ALT", "Alt"),
    "shift": ("SHIFT", "SHIFT", "Shift"),
    "logo": ("LOGO", "SUPER", "Super"),
    "super": ("LOGO", "SUPER", "Super"),
    "meta": ("LOGO", "SUPER", "Super"),
    "mod4": ("LOGO", "SUPER", "Super"),
}
MOD_ORDER = ("CTRL", "ALT", "SHIFT", "LOGO")

KEY_ALIASES = {
    "return": ("Return", "Return", "Return"),
    "enter": ("Return", "Return", "Return"),
    "space": ("space", "space", "Space"),
    "tab": ("Tab", "Tab", "Tab"),
    "backspace": ("BackSpace", "BackSpace", "Backspace"),
    "escape": ("Escape", "Escape", "Esc"),
    "esc": ("Escape", "Escape", "Esc"),
    "delete": ("Delete", "Delete", "Delete"),
    "del": ("Delete", "Delete", "Delete"),
    "insert": ("Insert", "Insert", "Insert"),
    "home": ("Home", "Home", "Home"),
    "end": ("End", "End", "End"),
    "page_up": ("Page_Up", "Prior", "Page Up"),
    "prior": ("Page_Up", "Prior", "Page Up"),
    "pageup": ("Page_Up", "Prior", "Page Up"),
    "page_down": ("Page_Down", "Next", "Page Down"),
    "next": ("Page_Down", "Next", "Page Down"),
    "pagedown": ("Page_Down", "Next", "Page Down"),
    "up": ("Up", "Up", "Up"),
    "down": ("Down", "Down", "Down"),
    "left": ("Left", "Left", "Left"),
    "right": ("Right", "Right", "Right"),
    "comma": ("comma", "comma", ","),
    "period": ("period", "period", "."),
    "slash": ("slash", "slash", "/"),
    "backslash": ("backslash", "backslash", "\\"),
    "minus": ("minus", "minus", "-"),
    "equal": ("equal", "equal", "="),
    "grave": ("grave", "grave", "`"),
    "bracketleft": ("bracketleft", "bracketleft", "["),
    "bracketright": ("bracketright", "bracketright", "]"),
    "semicolon": ("semicolon", "semicolon", ";"),
    "apostrophe": ("apostrophe", "apostrophe", "'"),
    "print": ("Print", "Print", "Print"),
    "pause": ("Pause", "Pause", "Pause"),
    "scroll_lock": ("Scroll_Lock", "Scroll_Lock", "Scroll Lock"),
}

KEYSYM_MODS = {
    0xFFE1: "shift", 0xFFE2: "shift",
    0xFFE3: "ctrl", 0xFFE4: "ctrl",
    0xFFE9: "alt", 0xFFEA: "alt",
    0xFFEB: "logo", 0xFFEC: "logo",
}

KEYSYM_NAMES = {
    0xFF08: "BackSpace", 0xFF09: "Tab", 0xFE20: "ISO_Left_Tab",
    0xFF0D: "Return", 0xFF1B: "Escape", 0xFF50: "Home",
    0xFF51: "Left", 0xFF52: "Up", 0xFF53: "Right", 0xFF54: "Down",
    0xFF55: "Page_Up", 0xFF56: "Page_Down", 0xFF57: "End",
    0xFF63: "Insert", 0xFFFF: "Delete", 0xFF8D: "KP_Enter", 0x0020: "space",
    **{0xFFBE + i: f"F{i + 1}" for i in range(12)},
}

ASCII_PUNCT_KEYSYMS = {
    0x21: "exclam", 0x22: "quotedbl", 0x23: "numbersign", 0x24: "dollar",
    0x25: "percent", 0x26: "ampersand", 0x27: "apostrophe", 0x28: "parenleft",
    0x29: "parenright", 0x2A: "asterisk", 0x2B: "plus", 0x2C: "comma",
    0x2D: "minus", 0x2E: "period", 0x2F: "slash",
    0x3A: "colon", 0x3B: "semicolon", 0x3C: "less", 0x3D: "equal",
    0x3E: "greater", 0x3F: "question", 0x40: "at",
    0x5B: "bracketleft", 0x5C: "backslash", 0x5D: "bracketright", 0x5E: "asciicircum",
    0x5F: "underscore", 0x60: "grave",
    0x7B: "braceleft", 0x7C: "bar", 0x7D: "braceright", 0x7E: "asciitilde",
}

EVDEV_MODS = {
    29: "ctrl", 97: "ctrl",
    42: "shift", 54: "shift",
    56: "alt", 100: "alt",
    125: "logo", 126: "logo",
}

EVDEV_KEYS = {
    1: "Escape", 2: "1", 3: "2", 4: "3", 5: "4", 6: "5", 7: "6", 8: "7", 9: "8", 10: "9", 11: "0",
    12: "minus", 13: "equal", 14: "BackSpace", 15: "Tab",
    16: "q", 17: "w", 18: "e", 19: "r", 20: "t", 21: "y", 22: "u", 23: "i", 24: "o", 25: "p",
    26: "bracketleft", 27: "bracketright", 28: "Return",
    30: "a", 31: "s", 32: "d", 33: "f", 34: "g", 35: "h", 36: "j", 37: "k", 38: "l",
    39: "semicolon", 40: "apostrophe", 41: "grave", 43: "backslash",
    44: "z", 45: "x", 46: "c", 47: "v", 48: "b", 49: "n", 50: "m",
    51: "comma", 52: "period", 53: "slash", 57: "space",
    59: "F1", 60: "F2", 61: "F3", 62: "F4", 63: "F5", 64: "F6", 65: "F7", 66: "F8", 67: "F9", 68: "F10",
    87: "F11", 88: "F12", 96: "Return",
    102: "Home", 103: "Up", 104: "Page_Up", 105: "Left", 106: "Right",
    107: "End", 108: "Down", 109: "Page_Down", 110: "Insert", 111: "Delete",
}


def parse_trigger(raw: str) -> tuple[str, str, str]:
    text = (raw or "").strip()
    if not text:
        return "", "", ""
    if "<" in text and ">" in text:
        mods_gtk = re.findall(r"<([^>]+)>", text)
        rest = re.sub(r"<[^>]+>", "", text).strip()
        tokens = mods_gtk + ([rest] if rest else [])
    else:
        tokens = [t.strip() for t in text.split("+") if t.strip()]
    if not tokens:
        return "", "", ""

    mods_seen: dict[str, tuple[str, str, str]] = {}
    key_tok = ""
    for tok in tokens:
        mod = MOD_MAP.get(tok.lower())
        if mod:
            mods_seen[mod[0]] = mod
        else:
            key_tok = tok
    if not key_tok:
        return "", "", ""

    low = key_tok.lower()
    if low in KEY_ALIASES:
        xdg_k, hypr_k, disp_k = KEY_ALIASES[low]
    elif re.fullmatch(r"f([1-9]|1[0-9]|2[0-4])", low):
        xdg_k = hypr_k = disp_k = low.upper()
    elif len(key_tok) == 1 and key_tok.isalnum():
        xdg_k = hypr_k = key_tok.lower()
        disp_k = key_tok.upper()
    elif re.fullmatch(r"[A-Za-z0-9_]+", key_tok):
        xdg_k = hypr_k = disp_k = key_tok
    else:
        return "", "", ""

    ordered = [mods_seen[m] for m in MOD_ORDER if m in mods_seen]
    return (
        "+".join([m[0] for m in ordered] + [xdg_k]),
        " + ".join([m[1] for m in ordered] + [hypr_k]),
        "+".join([m[2] for m in ordered] + [disp_k]),
    )


def safe_global_key(app_id: str, shortcut_id: str) -> str:
    raw = f"{app_id}:{shortcut_id}"
    slug = re.sub(r"[^A-Za-z0-9_-]+", "_", raw).strip("_")[:40] or "shortcut"
    return f"{slug}_{hashlib.sha1(raw.encode('utf-8')).hexdigest()[:8]}"


def lua_quote(s: str) -> str:
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "") + '"'
