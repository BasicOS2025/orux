#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check the actual freestanding decoder and parse every emitted wire map."""
import ctypes as C
import os
from pathlib import Path
import re
import subprocess
import tempfile
import time

root = Path(__file__).resolve().parents[1]
layouts = re.findall(r'\{"([a-z]{2})","', (root / "build/res/keymaps.h").read_text())
lib = C.CDLL("libxkbcommon.so.0")
def bind(name, args, result):
    f = getattr(lib, name)
    f.argtypes, f.restype = args, result
    return f
context_new = bind("xkb_context_new", [C.c_int], C.c_void_p)
context_drop = bind("xkb_context_unref", [C.c_void_p], None)
keymap_new = bind("xkb_keymap_new_from_string", [C.c_void_p,C.c_char_p,C.c_int,C.c_int], C.c_void_p)
keymap_drop = bind("xkb_keymap_unref", [C.c_void_p], None)
keymap_string = bind("xkb_keymap_get_as_string", [C.c_void_p,C.c_int], C.c_void_p)
libc = C.CDLL(None)
libc.free.argtypes = [C.c_void_p]
def serialize(k):
    p = keymap_string(k, 1)
    try:
        return C.string_at(p).replace(b"XF86KbdInputAssistPrevgrou ]",b"XF86KbdInputAssistPrevgroup ]").replace(
            b"XF86KbdInputAssistNextgrou ]",b"XF86KbdInputAssistNextgroup ]")
    finally:
        libc.free(p)

with tempfile.TemporaryDirectory() as temp:
    wrapper = Path(temp) / "wrapper.c"
    output = Path(temp) / "wrapper.so"
    wrapper.write_text('#include "wayland_keymap.h"\nsize_t build(unsigned i, uint8_t *p, size_t n) {return orux_wl_keymap_build(i,p,n);}\n')
    subprocess.run([os.environ.get("CC","cc"),"-shared","-fPIC","-O2","-Wall","-Wextra","-Werror",
                    "-I"+str(root/"src"),"-I"+str(root/"build/res"),str(wrapper),"-o",str(output)],check=True)
    build = C.CDLL(str(output)).build
    build.argtypes, build.restype = [C.c_uint,C.c_void_p,C.c_size_t],C.c_size_t
    original, isolated = context_new(0), context_new(1)
    assert original and isolated
    buf=C.create_string_buffer(131072)
    total_old=total_new=0
    for index, code in enumerate(layouts):
        source = ('xkb_keymap { xkb_keycodes { include "evdev+aliases(qwerty)" }; '
                  'xkb_types { include "complete" }; xkb_compatibility { include "complete" }; '
                  'xkb_symbols { include "pc+'+code+'+inet(evdev)" }; };').encode()
        t=time.perf_counter_ns();old=keymap_new(original,source,1,0);total_old+=time.perf_counter_ns()-t
        assert old
        size=build(index,buf,C.sizeof(buf))
        assert size>4096 and buf[size-1]==b'\0' and size==len(buf.value)+1
        assert buf.value==serialize(old),code
        t=time.perf_counter_ns();new=keymap_new(isolated,buf.value,1,0);total_new+=time.perf_counter_ns()-t
        assert new and serialize(new)==serialize(old),code
        guard=C.create_string_buffer(b'\x7f'*(size+1));assert build(index,guard,size-1)==0
        assert guard[size-1]==b'\x7f' and guard[size]==b'\x7f'
        keymap_drop(new);keymap_drop(old)
    assert build(len(layouts),buf,C.sizeof(buf))==0
    assert build(0,None,0)==0
    context_drop(isolated);context_drop(original)
    print(f"WAYLAND_KEYMAPS_OK {len(layouts)} layouts exact bytes and include-free parse; host parse {total_old/1e6:.1f}ms -> {total_new/1e6:.1f}ms")
