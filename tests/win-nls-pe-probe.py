#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Generate a small real PE32+ fixture for CompareStringOrdinal and ExitProcess."""
import struct,sys
from pathlib import Path
base=0x140000000;text_rva=0x1000;imports_rva=0x2000
idata=bytearray(512)
struct.pack_into('<IIIII',idata,0,imports_rva+64,0,0,imports_rva+144,imports_rva+104)
idata[144:157]=b'KERNEL32.dll\0'
for i,fn in enumerate((b'CompareStringOrdinal',b'ExitProcess')):
    hint=176+i*32
    for table in (64,104):struct.pack_into('<Q',idata,table+i*8,imports_rva+hint)
    idata[hint+2:hint+2+len(fn)]=fn
code=bytearray();first=base+text_rva+128;second=first+4
def call(i):
    code.extend(b'\xff\x15');code.extend(struct.pack('<i',imports_rva+104+i*8-(text_rva+len(code)+4)))
# Microsoft x64 ABI: home space, fifth stack argument, case-insensitive comparison.
code.extend(b'\x48\x83\xec\x38\x48\xb9'+struct.pack('<Q',first)+b'\xba\x02\0\0\0\x49\xb8'+struct.pack('<Q',second)+b'\x41\xb9\x02\0\0\0\xc7\x44\x24\x20\x01\0\0\0')
call(0);code.extend(b'\x83\xf8\x02\x75');jump=len(code);code.append(0)
code.extend(b'\x31\xc9');call(1)
code[jump]=len(code)-jump-1
code.extend(b'\xb9\x09\0\0\0');call(1)
assert len(code)<128;code.extend(bytes(128-len(code)));code.extend('aéAÉ'.encode('utf-16le'));code.extend(bytes(512-len(code)))
dos=bytearray(128);dos[:2]=b'MZ';struct.pack_into('<I',dos,60,len(dos))
header=bytearray(b'PE\0\0'+struct.pack('<HHIIIHH',0x8664,2,0,0,0,240,0x22));opt=bytearray(240)
struct.pack_into('<HBBIIIII',opt,0,0x20b,1,0,512,512,0,text_rva,text_rva);struct.pack_into('<Q',opt,24,base)
struct.pack_into('<IIHHHHHHIIIIHH',opt,32,4096,512,4,0,0,0,4,0,0,12288,512,0,3,0)
struct.pack_into('<QQQQII',opt,72,65536,4096,65536,4096,0,16);struct.pack_into('<II',opt,120,imports_rva,40);header.extend(opt)
for name,va,off,flags in ((b'.text',text_rva,512,0x60000020),(b'.idata',imports_rva,1024,0xc0000040)):
    header.extend(struct.pack('<8sIIIIIIHHI',name,512,va,512,off,0,0,0,0,flags))
image=dos+header;image.extend(bytes(512-len(image)));image.extend(code+idata)
Path(sys.argv[1]).write_bytes(image)
