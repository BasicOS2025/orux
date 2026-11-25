#!/usr/bin/env python3
"""Build a tiny PE32 or PE32+ console example with two real DLL imports."""
import struct
import sys
from pathlib import Path

is_64 = sys.argv[1] == "64"
base, text_rva, imports_rva = 0x400000, 0x1000, 0x2000
word = "Q" if is_64 else "I"
stride = struct.calcsize(word)
idata = bytearray(512)
for i, (dll, function) in enumerate(((b"msvcrt.dll", b"puts"), (b"kernel32.dll", b"ExitProcess"))):
    lookup, iat, name, hint = (64 + i * 96 + x for x in (0, 16, 32, 56))
    struct.pack_into("<IIIII", idata, i * 20, imports_rva + lookup, 0, 0, imports_rva + name, imports_rva + iat)
    for thunk in (lookup, iat):
        struct.pack_into("<" + word, idata, thunk, imports_rva + hint)
    idata[name:name + len(dll)] = dll
    idata[hint + 2:hint + 2 + len(function)] = function

text = bytearray()
message = b"Merhaba: Windows PE32+\0" if is_64 else b"Merhaba: Windows PE32\0"
message_addr = base + text_rva + 64

def call(iat_rva):
    text.extend(b"\xff\x15")
    addr = iat_rva - (text_rva + len(text) + 4) if is_64 else base + iat_rva
    text.extend(struct.pack("<i", addr))

if is_64:
    text.extend(b"\x48\x83\xec\x28\xb9" + struct.pack("<I", message_addr))
    call(imports_rva + 80)
    text.extend(b"\x31\xc9")
else:
    text.extend(b"\x68" + struct.pack("<I", message_addr))
    call(imports_rva + 80)
    text.extend(b"\x83\xc4\x04\x6a\x00")
call(imports_rva + 176)
text.extend(bytes(64 - len(text)) + message)
text.extend(bytes(512 - len(text)))

dos = bytearray(128)
dos[:2] = b"MZ"
struct.pack_into("<I", dos, 60, len(dos))
opt_size = 240 if is_64 else 224
header = bytearray(b"PE\0\0" + struct.pack("<HHIIIHH", 0x8664 if is_64 else 0x14C, 2, 0, 0, 0, opt_size, 0x22 if is_64 else 0x102))
opt = bytearray(opt_size)
struct.pack_into("<HBBIIIII", opt, 0, 0x20B if is_64 else 0x10B, 1, 0, 512, 512, 0, text_rva, text_rva)
if is_64:
    struct.pack_into("<Q", opt, 24, base)
else:
    struct.pack_into("<II", opt, 24, imports_rva, base)
struct.pack_into("<IIHHHHHHIIIIHH", opt, 32, 4096, 512, 4, 0, 0, 0, 4, 0, 0, 12288, 512, 0, 3, 0)
struct.pack_into("<" + word * 4 + "II", opt, 72, 65536, 4096, 65536, 4096, 0, 16)
dirs = 112 if is_64 else 96
struct.pack_into("<II", opt, dirs + 8, imports_rva, 60)
header.extend(opt)
for name, va, off, flags in ((b".text", text_rva, 512, 0x60000020), (b".idata", imports_rva, 1024, 0xC0000040)):
    header.extend(struct.pack("<8sIIIIIIHHI", name, 512, va, 512, off, 0, 0, 0, 0, flags))
image = dos + header
image.extend(bytes(512 - len(image)))
image.extend(text + idata)
Path(sys.argv[2]).write_bytes(image)
