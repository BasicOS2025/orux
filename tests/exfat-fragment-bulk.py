#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Create a disposable actual exFAT image and verify fragment-aware reads."""
from pathlib import Path
import subprocess
import sys
import tempfile

repo = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix="basicos-exfat-fragment-") as temp:
    root = Path(temp)
    (root/"tree/apps").mkdir(parents=True)
    (root/"tree/boot").mkdir()
    mbr = bytearray(512)
    mbr[510:] = b"\x55\xaa"
    (root/"mbr.img").write_bytes(mbr)
    (root/"core.img").write_bytes(bytes(1024))
    (root/"fat.img").write_bytes(bytes(8*1024*1024))
    (root/"tree/boot/config").write_text("set orxlang=tr\nset orxkeys=us\n")
    with (root/"tree/apps/fixture.bin").open("wb") as fixture:
        for i in range(1024):
            fixture.write(bytes((i*17+(j>>3)*31+j*5)&255 for j in range(8192)))
    subprocess.run([sys.executable,str(repo/"tools/disk-image.py"),str(root),
                    str(root/"install.img"),"--system-only","--cluster-kib","8"],check=True)
    executable=root/"exfat-fragment-bulk"
    subprocess.run(["gcc","-O2","-std=c11","-Wall","-Wextra","-Werror",
                    "-I"+str(repo/"src"),str(repo/"src/exfat.c"),
                    str(repo/"tests/exfat-fragment-bulk.c"),"-o",str(executable)],check=True)
    subprocess.run([str(executable),str(root/"system.img"),"optimized"],check=True)
