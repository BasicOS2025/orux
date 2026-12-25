#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Compile standard XKB layouts as PS/2 scan code lookup tables."""
import ctypes as c
import json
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

# Serialize exactly the formerly transmitted include-based keymap. Wayland
# clients can parse it without reopening xkeyboard-config on every connection.
keymap_from_string = bind("xkb_keymap_new_from_string",
                          [c.c_void_p, c.c_char_p, c.c_int, c.c_int], c.c_void_p)
keymap_as_string = bind("xkb_keymap_get_as_string", [c.c_void_p, c.c_int], c.c_void_p)
libc = c.CDLL(None)
libc.free.argtypes = [c.c_void_p]
def serialize(keymap):
    ptr = keymap_as_string(keymap, 1)
    if not ptr:
        raise RuntimeError("Cannot serialize XKB keymap")
    try:
        return c.string_at(ptr)
    finally:
        libc.free(ptr)

def normalize_serialization(content):
    # libxkbcommon 1.5 serializes these two long keysym names one byte short.
    # Restore the documented keysym names before sharing the wire keymap.
    return content.replace(b"XF86KbdInputAssistPrevgrou ]", b"XF86KbdInputAssistPrevgroup ]").replace(
        b"XF86KbdInputAssistNextgrou ]", b"XF86KbdInputAssistNextgroup ]")

min_key = bind("xkb_keymap_min_keycode", [c.c_void_p], c.c_uint)
max_key = bind("xkb_keymap_max_keycode", [c.c_void_p], c.c_uint)
key_layouts = bind("xkb_keymap_num_layouts_for_key", [c.c_void_p,c.c_uint], c.c_uint)
key_levels = bind("xkb_keymap_num_levels_for_key", [c.c_void_p,c.c_uint,c.c_uint], c.c_uint)
def symbols_at(keymap, key, group, level):
    symbols=c.POINTER(c.c_uint)()
    count=syms(keymap,key,group,level,c.byref(symbols))
    return tuple(symbols[i] for i in range(count))
def equivalent_keys(original, parsed):
    if (min_key(original),max_key(original)) != (min_key(parsed),max_key(parsed)):
        return False
    for key in range(min_key(original),max_key(original)+1):
        groups=key_layouts(original,key)
        if groups!=key_layouts(parsed,key):
            return False
        for group in range(groups):
            levels=key_levels(original,key,group)
            if levels!=key_levels(parsed,key,group):
                return False
            for level in range(levels):
                if symbols_at(original,key,group,level)!=symbols_at(parsed,key,group,level):
                    return False
    return True

context = context_new(0)
isolated = context_new(1)  # XKB_CONTEXT_NO_DEFAULT_INCLUDES
assert context and isolated
lines, line_ids, sequence, layouts_end = [], {}, [], [0]
max_size = 0
for code, _ in layouts:
    source = ('xkb_keymap { xkb_keycodes { include "evdev+aliases(qwerty)" }; '
              'xkb_types { include "complete" }; xkb_compatibility { include "complete" }; '
              'xkb_symbols { include "pc+' + code + '+inet(evdev)" }; };').encode()
    keymap = keymap_from_string(context, source, 1, 0)
    if not keymap:
        raise RuntimeError(f"Cannot compile Wayland XKB layout {code}")
    content = normalize_serialization(serialize(keymap))
    parsed = keymap_from_string(isolated, content, 1, 0)
    if not parsed:
        raise RuntimeError(f"Wayland XKB layout {code} requires external includes")
    if normalize_serialization(serialize(parsed)) != content or not equivalent_keys(keymap, parsed):
        raise RuntimeError(f"Wayland XKB layout {code} did not round trip")
    keymap_drop(parsed)
    keymap_drop(keymap)
    max_size = max(max_size, len(content) + 1)
    for line in content.splitlines(keepends=True):
        if line not in line_ids:
            line_ids[line] = len(lines)
            lines.append(line)
        sequence.append(line_ids[line])
    layouts_end.append(len(sequence))
    assert b"".join(lines[i] for i in sequence[layouts_end[-2]:]) == content
context_drop(isolated)
context_drop(context)
assert len(lines) < 65536
offsets = [0]
for line in lines:
    offsets.append(offsets[-1] + len(line))
def array(target, typ, name, values):
    target.write(f"static const {typ} {name}[]={{\n")
    for i in range(0, len(values), 16):
        target.write("    " + ",".join(map(str, values[i:i+16])) + ",\n")
    target.write("};\n")
with (out / "wayland-keymap-data.h").open("w", encoding="ascii") as target:
    target.write("/* Generated from xkeyboard-config by tools/keymaps.py. */\n")
    target.write(f"#define ORUX_WL_KEYMAP_COUNT {len(layouts)}u\n")
    target.write(f"#define ORUX_WL_KEYMAP_CAPACITY {(max_size+4095)//4096*4096}u\n")
    target.write("static const char orux_wl_keymap_lines[]=\n")
    for line in lines:
        target.write("    " + json.dumps(line.decode("ascii")) + "\n")
    target.write(";\n")
    array(target, "uint32_t", "orux_wl_keymap_offsets", offsets)
    array(target, "uint16_t", "orux_wl_keymap_sequence", sequence)
    array(target, "uint32_t", "orux_wl_keymap_layouts", layouts_end)
