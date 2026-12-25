#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
import pathlib, struct, subprocess, tempfile, zlib
def chunk(kind,data):
    return struct.pack(">I",len(data))+kind+data+struct.pack(">I",zlib.crc32(kind+data))
def png(w,h,c,mode="good"):
    # Apply all five PNG filters on successive rows, verifying the actual
    # decoded pixel values, including split consecutive IDAT chunks.
    prev=bytes(w*c); raw=bytearray()
    for y in range(h):
        row=bytes((x*13+y*7+k*31)&255 for x in range(w) for k in range(c))
        filter=y%5; encoded=bytearray([filter])
        if mode=="filter" and y==0:encoded[0]=5
        for i,value in enumerate(row):
            a=row[i-c] if i>=c else 0;b=prev[i];d=prev[i-c] if i>=c else 0
            p=a+b-d
            pred=(a,b,d)[min(range(3),key=lambda j:abs(p-(a,b,d)[j]))]
            delta=(0,a,b,(a+b)//2,pred)[filter]
            encoded.append((value-delta)&255)
        raw+=encoded;prev=row
    payload=zlib.compress(raw)
    if mode=="adler":payload=payload[:-1]+bytes([payload[-1]^1])
    split=len(payload)//2
    result=b"\x89PNG\r\n\x1a\n"+chunk(b"IHDR",struct.pack(">IIBBBBB",w,h,8,6 if c==4 else 2,0,0,0))
    result+=chunk(b"IDAT",payload[:split])+chunk(b"IDAT",payload[split:])+chunk(b"IEND",b"")
    if mode=="crc":result=result[:-1]+bytes([result[-1]^1])
    if mode=="truncate":result=result[:-4]
    return result
with tempfile.TemporaryDirectory() as d:
    stage=pathlib.Path(d)
    paths=[]
    for name,content in (("small",png(67,41,3)),("large",png(1024,768,4)),("crc",png(67,41,3,"crc")),("truncate",png(67,41,3,"truncate")),("adler",png(67,41,3,"adler")),("filter",png(67,41,3,"filter"))):
        dest=stage/(name+".png");dest.write_bytes(content);paths.append(str(dest))
    exe=stage/"png-test"
    subprocess.run(["gcc","-O2","-std=gnu11","-Wall","-Wextra","-Werror","-Isrc","src/png/frame.c","src/png/puff.c","src/xz/xz_crc32.c","tests/png-workspace.c","-o",str(exe)],check=True)
    subprocess.run([str(exe),*paths],check=True)
