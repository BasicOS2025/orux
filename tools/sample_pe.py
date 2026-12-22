#!/usr/bin/env python3
"""Build small PE console programs and a setup.exe fixture with real imports."""
import struct
import sys
from pathlib import Path

is_64 = sys.argv[1] == "64"
mode = sys.argv[3] if len(sys.argv) > 3 else "console"
install_demo = mode == "setup"
mines = mode == "mines"
use_winapi = mode == "winapi" or mines
if install_demo and is_64:
    raise ValueError("The setup fixture uses the Win32 calling convention")
base, text_rva, imports_rva = (0x140000000 if use_winapi and is_64 else 0x400000), 0x1000, 0x2000
word = "Q" if is_64 else "I"
stride = struct.calcsize(word)
idata = bytearray(512)
if use_winapi or install_demo:
    descriptor_size = 40
    struct.pack_into("<IIIII", idata, 0, imports_rva + 64, 0, 0, imports_rva + 144, imports_rva + 104)
    idata[144:157] = b"KERNEL32.dll\0"
    functions = ((b"CreateDirectoryA", b"CreateFileA", b"WriteFile", b"CloseHandle", b"ExitProcess")
                 if install_demo else (b"GetStdHandle", b"WriteFile", b"ExitProcess"))
    if mines:
        if is_64: raise ValueError("Mines uses Win32")
        functions = (b"GetStdHandle", b"WriteFile", b"ReadFile", b"ExitProcess")
    for i, function in enumerate(functions):
        hint = 176 + i * 24
        for table in (64, 104):
            struct.pack_into("<" + word, idata, table + i * stride, imports_rva + hint)
        idata[hint + 2:hint + 2 + len(function)] = function
else:
    descriptor_size = 60
    for i, (dll, function) in enumerate(((b"msvcrt.dll", b"puts"), (b"kernel32.dll", b"ExitProcess"))):
        lookup, iat, name, hint = (64 + i * 96 + x for x in (0, 16, 32, 56))
        struct.pack_into("<IIIII", idata, i * 20, imports_rva + lookup, 0, 0, imports_rva + name, imports_rva + iat)
        for thunk in (lookup, iat):
            struct.pack_into("<" + word, idata, thunk, imports_rva + hint)
        idata[name:name + len(dll)] = dll
        idata[hint + 2:hint + 2 + len(function)] = function

text = bytearray()
message = b"Merhaba: Windows PE32+\0" if is_64 else b"Merhaba: Windows PE32\0"
message_rva = text_rva + 128
message_addr = base + message_rva
if use_winapi:
    message = b"Windows console via WriteFile\n"

def call(iat_rva):
    text.extend(b"\xff\x15")
    addr = iat_rva - (text_rva + len(text) + 4) if is_64 else base + iat_rva
    text.extend(struct.pack("<i", addr))

def push(value):
    if -128 <= value <= 127:
        text.extend(b"\x6a" + struct.pack("<b", value))
    else:
        text.extend(b"\x68" + struct.pack("<I", value))

def import_call(index):
    call(imports_rva + 104 + index * stride)

if install_demo:
    payload = Path(sys.argv[4]).read_bytes()
    folder = b"Demo\0"
    path = b"Demo\\Welcome.exe\0"
    payload_address = base + text_rva + 512
    push(0)
    push(message_addr)
    import_call(0)
    for arg in (0, 128, 2, 0, 0, 0x40000000, message_addr + len(folder)):
        push(arg)
    import_call(1)
    text.extend(b"\x89\xc3")
    for arg in (0, 0, len(payload), payload_address):
        push(arg)
    text.extend(b"\x53")
    import_call(2)
    text.extend(b"\x53")
    import_call(3)
    text.extend(b"\x85\xc0\x74\x08")
    push(0)
    import_call(4)
    push(1)
    import_call(4)
    message = folder + path
elif use_winapi and is_64:
    text.extend(b"\x48\x83\xec\x28\xb9" + struct.pack("<I", 0xfffffff5))
    call(imports_rva + 104)
    text.extend(b"\x48\x89\xc1\x48\x8d\x15")
    text.extend(struct.pack("<i", message_rva - text_rva - len(text) - 4))
    text.extend(b"\x41\xb8" + struct.pack("<I", len(message)) + b"\x45\x31\xc9")
    call(imports_rva + 104 + stride)
    text.extend(b"\x31\xc9")
    call(imports_rva + 104 + 2 * stride)
elif use_winapi:
    text.extend(b"\x6a\xf5")
    call(imports_rva + 104)
    text.extend(b"\x6a\x00\x6a\x00\x6a" + bytes([len(message)]))
    text.extend(b"\x68" + struct.pack("<I", message_addr) + b"\x50")
    call(imports_rva + 104 + stride)
    text.extend(b"\x6a\x00")
    call(imports_rva + 104 + 2 * stride)
elif is_64:
    text.extend(b"\x48\x83\xec\x28\xb9" + struct.pack("<I", message_addr))
    call(imports_rva + 80)
    text.extend(b"\x31\xc9")
    call(imports_rva + 176)
else:
    text.extend(b"\x68" + struct.pack("<I", message_addr))
    call(imports_rva + 80)
    text.extend(b"\x83\xc4\x04\x6a\x00")
    call(imports_rva + 176)
text.extend(bytes(128 - len(text)) + message)
text.extend(bytes(512 - len(text)))
if install_demo:
    text.extend(payload)
    text.extend(bytes((-len(text)) % 512))
    if len(text) > 4096:
        raise ValueError("Installer body overlaps the import table")

if mines:
    text = bytearray(Path(sys.argv[4]).read_bytes())
    if not 0 < len(text) <= 4096: raise ValueError("Invalid game code size")
    text.extend(bytes(-len(text) % 512))

dos = bytearray(128)
dos[:2] = b"MZ"
struct.pack_into("<I", dos, 60, len(dos))
opt_size = 240 if is_64 else 224
header = bytearray(b"PE\0\0" + struct.pack("<HHIIIHH", 0x8664 if is_64 else 0x14C, 2, 0, 0, 0, opt_size, 0x22 if is_64 else 0x102))
opt = bytearray(opt_size)
struct.pack_into("<HBBIIIII", opt, 0, 0x20B if is_64 else 0x10B, 1, 0, len(text), 512, 0, text_rva, text_rva)
if is_64:
    struct.pack_into("<Q", opt, 24, base)
else:
    struct.pack_into("<II", opt, 24, imports_rva, base)
struct.pack_into("<IIHHHHHHIIIIHH", opt, 32, 4096, 512, 4, 0, 0, 0, 4, 0, 0, 12288, 512, 0, 3, 0)
struct.pack_into("<" + word * 4 + "II", opt, 72, 65536, 4096, 65536, 4096, 0, 16)
dirs = 112 if is_64 else 96
struct.pack_into("<II", opt, dirs + 8, imports_rva, descriptor_size)
header.extend(opt)
for name, va, off, size, flags in (
    (b".text", text_rva, 512, len(text), 0x60000020),
    (b".idata", imports_rva, 512 + len(text), len(idata), 0xC0000040),
):
    header.extend(struct.pack("<8sIIIIIIHHI", name, size, va, size, off, 0, 0, 0, 0, flags))
image = dos + header
image.extend(bytes(512 - len(image)))
image.extend(text + idata)
Path(sys.argv[2]).write_bytes(image)
