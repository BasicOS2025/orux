#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Compile standard XKB layouts as PS/2 scan code lookup tables."""
import ctypes as c
import sys
from pathlib import Path

layouts = (
    ("us", "US QWERTY"), ("tr", "Türkçe Q"), ("gb", "UK QWERTY"), ("de", "Deutsch"),
    ("fr", "Français"), ("es", "Español"), ("it", "Italiano"), ("pt", "Português"),
    ("br", "Português (Brasil)"), ("nl", "Nederlands"), ("be", "Belgique"),
    ("pl", "Polski"), ("cz", "Čeština"), ("ro", "Română"), ("hu", "Magyar"),
    ("se", "Svenska"), ("dk", "Dansk"), ("no", "Norsk"), ("fi", "Suomi"),
    ("ru", "Русский"), ("ua", "Українська"), ("gr", "Ελληνικά"),
    ("ch", "Schweiz"), ("hr", "Hrvatski"),
)

class Names(c.Structure):
    _fields_ = [(field, c.c_char_p) for field in ("rules", "model", "layout", "variant", "options")]

lib = c.CDLL("libxkbcommon.so.0")

def bind(name, argtypes, restype):
    function = getattr(lib, name)
    function.argtypes, function.restype = argtypes, restype
    return function

context_new = bind("xkb_context_new", [c.c_int], c.c_void_p)
keymap_new = bind("xkb_keymap_new_from_names", [c.c_void_p, c.POINTER(Names), c.c_int], c.c_void_p)
keymap_drop = bind("xkb_keymap_unref", [c.c_void_p], None)
context_drop = bind("xkb_context_unref", [c.c_void_p], None)
syms = bind("xkb_keymap_key_get_syms_by_level",
            [c.c_void_p, c.c_uint, c.c_uint, c.c_uint, c.POINTER(c.POINTER(c.c_uint))], c.c_int)
to_utf = bind("xkb_keysym_to_utf32", [c.c_uint], c.c_uint)
dead = dict(zip(range(0xfe50, 0xfe5d), "`´^~¯˘˙¨°˝ˇ¸˛"))
context = context_new(0)
assert context
out = Path(sys.argv[1])
glyphs = set()
with (out / "keymaps.h").open("w", encoding="utf-8") as target:
    target.write("/* Generated from xkeyboard-config. */\n")
    target.write("static const struct language_option key_options[]={\n")
    for code, label in layouts:
        target.write(f'    {{"{code}","{label}"}},\n')
        glyphs.update(label)
    target.write("};\nstatic const uint16_t keymaps[][96][4]={\n")
    for code, _ in layouts:
        keymap = keymap_new(context, c.byref(Names(b"evdev", b"pc105", code.encode(), None, None)), 0)
        if not keymap:
            raise RuntimeError(f"Cannot build XKB layout {code}")
        target.write("    {\n")
        for scan in range(96):
            levels = []
            for level in range(4):
                symbols = c.POINTER(c.c_uint)()
                count = syms(keymap, scan + 8, 0, level, c.byref(symbols))
                symbol = symbols[0] if count else 0
                value = ord(dead[symbol]) if symbol in dead else to_utf(symbol)
                value = value if 32 <= value < 65536 and value != 127 else 0
                if value:
                    glyphs.add(chr(value))
                levels.append(value)
            if any(levels):
                target.write(f"        [{scan}]={{{','.join(map(str, levels))}}},\n")
        target.write("    },\n")
        keymap_drop(keymap)
    target.write("};\n")
context_drop(context)
(out / "keychars.txt").write_text("".join(sorted(glyphs)), encoding="utf-8")
