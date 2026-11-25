#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Embed GRUB in the MBR gap and append the FAT16 system partition."""
import struct
import sys
from pathlib import Path

directory = Path(sys.argv[1])
sector = 512
first_partition = 2048
mbr = bytearray((directory / "mbr.img").read_bytes())
core = bytearray((directory / "core.img").read_bytes())
fat = (directory / "fat.img").read_bytes()
core_sectors = (len(core) + sector - 1) // sector
assert len(mbr) == sector and mbr[510:] == b"\x55\xaa"
assert 1 < core_sectors < first_partition - 1
assert len(fat) % sector == 0 and fat[54:62] == b"FAT16   "
# GRUB boot.img points at diskboot.img, whose block list loads the remaining core.
struct.pack_into("<Q", mbr, 0x5c, 1)
mbr[0x1b8:0x1bc] = b"ORUX"
mbr[0x1be:0x1fe] = bytes(64)
struct.pack_into("<B3sB3sII", mbr, 0x1be, 0x80, b"\xfe\xff\xff", 0xef,
                 b"\xfe\xff\xff", first_partition, len(fat) // sector)
core[488:500] = bytes(12)
struct.pack_into("<QHH", core, 500, 2, core_sectors - 1, 0x820)
prefix = mbr + core
prefix.extend(bytes(first_partition * sector - len(prefix)))
prefix[(first_partition-1)*sector:(first_partition-1)*sector+8] = b"BASICCFG"
image = prefix + fat
language = image.index(b"set orxlang=tr\n") + len(b"set orxlang=")
assert image.find(b"set orxlang=tr\n", language) == -1 and language % sector != 511
(directory / "system.img").write_bytes(image)
keyboard = image.index(b"set orxkeys=us\n") + len(b"set orxkeys=")
assert image.find(b"set orxkeys=us\n", keyboard) == -1 and keyboard % sector != 511
header = struct.pack("<8sIII", b"ORUXINST", len(image) // sector, language, keyboard)
Path(sys.argv[2]).write_bytes(header.ljust(sector, b"\0") + image)
