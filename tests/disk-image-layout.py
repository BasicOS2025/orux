#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check image geometry, true contiguous extent flags and production exclusion."""
import pathlib
import struct
import subprocess
import sys
import tempfile

SECTOR=512
SYSTEM=18432
BOOT=2048
ROOT=pathlib.Path(__file__).resolve().parents[1]
def u32(buf,i):return struct.unpack_from("<I",buf,i)[0]
def u64(buf,i):return struct.unpack_from("<Q",buf,i)[0]
def checksum(raw):
    value=0
    for i,byte in enumerate(raw):
        if i in (2,3):continue
        value=(((value>>1)|(value<<15))+byte)&0xffff
    return value
def inspect(image,kib,production,expected):
    with image.open("rb") as f:
        def read(sector,count=1):
            f.seek(sector*SECTOR);data=f.read(count*SECTOR)
            assert len(data)==count*SECTOR
            return data
        boot=read(SYSTEM)
        assert boot[3:11]==b"EXFAT   " and boot[108]==9
        stride=1<<boot[109];cluster_size=stride*SECTOR
        assert cluster_size==kib*1024
        fat_start=u32(boot,80);fat_len=u32(boot,84);heap=u32(boot,88);clusters=u32(boot,92)
        assert fat_len*128>=clusters+2 and heap>=fat_start+fat_len
        fat=read(SYSTEM+fat_start,fat_len)
        def cluster(n):
            assert 2<=n<clusters+2
            return read(SYSTEM+heap+(n-2)*stride,stride)
        def chain(start,length=None,contiguous=False):
            chunks=[];seen=set()
            while start<0xfffffff8 and (length is None or sum(map(len,chunks))<length):
                assert start not in seen;seen.add(start);chunks.append(cluster(start))
                start=start+1 if contiguous else u32(fat,start*4)
            out=b"".join(chunks)
            if length is not None:
                assert len(out)>=length
                return out[:length]
            return out
        def entries(data):
            pos=0;out={}
            while pos+32<=len(data):
                if data[pos]==0:break
                if data[pos]!=0x85:pos+=32;continue
                count=data[pos+1]+1
                raw=data[pos:pos+32*count];assert len(raw)==32*count and checksum(raw)==struct.unpack_from("<H",raw,2)[0]
                stream=raw[32:64];assert stream[0]==0xc0
                pieces=b"".join(raw[i+2:i+32] for i in range(64,len(raw),32))
                name=pieces[:stream[3]*2].decode("utf-16le")
                out[name]=(stream[1],u32(stream,20),u64(stream,24))
                pos+=len(raw)
            return out
        root=entries(chain(u32(boot,96)))
        for name in ("apps","usr"):
            flags,start,size=root[name];assert flags==1 and size>=32768 and size%32768==0
        flags,start,size=root["apps"]
        apps=entries(chain(start,size))
        assert ("nested-cow-probe.elf" in apps)!=production
        flags,start,size=root["usr"]
        usr=entries(chain(start,size))
        flags,start,size=usr["large.bin"]
        assert flags==3 and size==len(expected)
        assert chain(start,size,True)==expected
        flags,start,size=usr["empty"]
        assert (flags,start,size)==(1,0,0)
        for i in range(40):
            flags,start,size=usr[f"small-{i:02d}"]
            assert flags==3 and size==3 and chain(start,size,True)==b"abc"

with tempfile.TemporaryDirectory(prefix="basicos-layout-test-") as tmp:
    d=pathlib.Path(tmp)
    mbr=bytearray(SECTOR);mbr[-2:]=b"\x55\xaa"
    (d/"mbr.img").write_bytes(mbr);(d/"core.img").write_bytes(bytes(1024))
    fat=bytearray((SYSTEM-BOOT)*SECTOR)
    marker=b"set orxlang=tr\nset orxkeys=us\n"
    fat[512:512+len(marker)]=marker
    (d/"fat.img").write_bytes(fat)
    tree=d/"tree";(tree/"apps").mkdir(parents=True);(tree/"usr").mkdir()
    (tree/"apps"/"nested-cow-probe.elf").write_bytes(b"fixture")
    large=bytes(range(256))*300
    (tree/"usr"/"large.bin").write_bytes(large);(tree/"usr"/"empty").touch()
    for i in range(40):(tree/"usr"/f"small-{i:02d}").write_bytes(b"abc")
    sizes=[]
    for kib,prod in ((32,False),(8,False),(8,True)):
        args=[sys.executable,str(ROOT/"tools/disk-image.py"),str(d),str(d/"install.img"),"--system-only","--cluster-kib",str(kib)]
        if prod:args.append("--production")
        result=subprocess.check_output(args,text=True)
        values=dict(word.split("=",1) for word in result.split() if "=" in word)
        sizes.append(int(values["file_allocated"]))
        assert int(values["dir_allocated"])>=3*32768
        assert int(values["excluded_files"])==int(prod)
        inspect(d/"system.img",kib,prod,large)
        assert (tree/"apps"/"nested-cow-probe.elf").read_bytes()==b"fixture"
    assert sizes[1]<sizes[0] and sizes[2]<sizes[1]
    print("EXFAT_CONTIGUOUS_LAYOUT_OK",sizes)
