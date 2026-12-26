#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Minimal synthetic NTFS parser regression disk (not a mountable full NTFS OS volume).
The NTFS boot sector, MFT records, update-sequence fixups and mapping pairs
are deliberately generated, including malformed and unsupported streams.
Guest test disk must be attached read-only or with a disposable overlay.
"""
import struct
import sys
from pathlib import Path

SECTOR, CLUSTER, RECORD, MFT_LCN, DISK_SIZE = 512, 4096, 1024, 4, 32*1024*1024
img = bytearray(DISK_SIZE)
def put(b, fmt, at, *values): struct.pack_into("<"+fmt,b,at,*values)
def align(n): return (n+7)&~7
def resident(kind, value, flags=0):
    a=bytearray(align(24+len(value)))
    put(a,"II",0,kind,len(a)); put(a,"H",12,flags)
    put(a,"IH",16,len(value),24); a[24:24+len(value)]=value
    return a
def mapping(runs):
    out=bytearray(); last=0
    for count,lcn in runs:
        n=max(1,(count.bit_length()+7)//8)
        if lcn is None: d=0; raw=b""
        else:
            delta=lcn-last; last=lcn
            d=next(k for k in range(1,9) if -(1<<(8*k-1))<=delta<(1<<(8*k-1)))
            raw=delta.to_bytes(d,"little",signed=True)
        out+=bytes([n|(d<<4)])+count.to_bytes(n,"little")+raw
    return out+b"\x00"
def nonresident(runs, size, initialized=None, flags=0, malformed=False):
    pairs=mapping(runs)
    off=72 if flags&0x8000 else 64
    a=bytearray(align(off+len(pairs)))
    put(a,"II",0,128,len(a)); a[8]=1; put(a,"H",12,flags)
    put(a,"QQH",16,0,sum(c for c,_ in runs)-1,off)
    put(a,"QQQ",40,sum(c for c,l in runs if l is not None)*CLUSTER,size,size if initialized is None else initialized)
    a[off:off+len(pairs)]=pairs
    if malformed: a[off]=0xff
    return a
def filename(name):
    utf=name.encode("utf-16le"); v=bytearray(66+len(utf)); put(v,"Q",0,5)
    v[64]=len(utf)//2; v[65]=1; v[66:]=utf
    return resident(48,v)
def mft(n,attrs,flags=1):
    r=bytearray(RECORD); r[:4]=b"FILE"; put(r,"HH",4,48,3); put(r,"HHH",16,1,1,56)
    put(r,"H",22,flags); off=56
    for a in attrs:
        assert off+len(a)+8<RECORD
        r[off:off+len(a)]=a; off+=len(a)
    put(r,"I",off,0xffffffff); put(r,"II",24,off+8,RECORD)
    tag=0xA55A; put(r,"H",48,tag)
    for i in (1,2):
        end=SECTOR*i-2; r[48+2*i:48+2*i+2]=r[end:end+2]; put(r,"H",end,tag)
    pos=MFT_LCN*CLUSTER+n*RECORD; img[pos:pos+RECORD]=r
def pattern(i): return (i*17+(i>>9)*13+29)&255
def write_runs(runs,size,initialized=None):
    initialized=size if initialized is None else initialized
    expected=bytearray(size); logical=0
    for count,lcn in runs:
        span=count*CLUSTER
        for i in range(span):
            x=logical+i
            if x<size and lcn is not None:
                byte=pattern(x)
                img[lcn*CLUSTER+i]=byte
                if x<initialized: expected[x]=byte
        logical+=span
    return expected

# BPB
img[0:3]=b"\xeb\x52\x90"; img[3:11]=b"NTFS    "
put(img,"H",11,512); img[13]=CLUSTER//SECTOR
put(img,"QQQ",40,DISK_SIZE//SECTOR,MFT_LCN,0)
img[64]=(-10)&255; put(img,"H",510,0xaa55)
img[80:96]=b"BASICOSNTFSBENCH"
mft(0,[nonresident([(16,MFT_LCN)],16*CLUSTER)])
volinfo=bytearray(12); volinfo[8]=3; volinfo[9]=1
mft(3,[resident(112,volinfo)])
mft(5,[],3)
mft(16,[filename("resident.txt"),resident(128,b"BasicOS test")])
runs=[(512,2048),(512,512)]
size=4*1024*1024
mft(17,[filename("bench.bin"),nonresident(runs,size)])
write_runs(runs,size)
runs=[(1,None if i==34 else (3500+i if i&1 else 3000+i)) for i in range(40)]
size=40*CLUSTER
mft(18,[filename("fragmented.bin"),nonresident(runs,size,size-123,0x8000)])
write_runs(runs,size,size-123)
for i in range(19,23): mft(i,[filename("small%d.txt"%i),resident(128,("small%d"%i).encode())])
mft(23,[filename("bad-run.bin"),nonresident([(1,3800)],CLUSTER,malformed=True)])
mft(24,[filename("write.bin"),nonresident([(1,3900),(1,3800)],CLUSTER*2)])
write_runs([(1,3900),(1,3800)],CLUSTER*2)
mft(25,[filename("compressed.bin"),nonresident([(1,3900)],CLUSTER,flags=1)])
mft(26,[filename("encrypted.bin"),nonresident([(1,3900)],CLUSTER,flags=0x4000)])
mft(27,[filename("extension.bin"),resident(32,b"x"),nonresident([(1,3900)],CLUSTER)])
mft(28,[filename("out-of-bounds.bin"),nonresident([(1,9000)],CLUSTER)])
Path(sys.argv[1]).write_bytes(img)
