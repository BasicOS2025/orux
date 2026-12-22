#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Build a FAT EFI / exFAT system disk and a compact installation payload."""
import re
import struct
import sys
from pathlib import Path

SECTOR = 512
CLUSTER = 32768
PER_CLUSTER = CLUSTER // SECTOR
BOOT = 2048
SYSTEM = 18432
DISK_SECTORS = 1024 * 2048
VOLUME_SECTORS = DISK_SECTORS - SYSTEM
FAT_START = 128
FAT_LENGTH = ((VOLUME_SECTORS // PER_CLUSTER + 2) * 4 + SECTOR - 1) // SECTOR
HEAP = (FAT_START + FAT_LENGTH + PER_CLUSTER - 1) // PER_CLUSTER * PER_CLUSTER
CLUSTERS = (VOLUME_SECTORS - HEAP) // PER_CLUSTER
upcase_text = Path(__file__).with_name("exfat-upcase.h").read_text()
UPCASE = bytes(int(value, 16) for value in re.findall(r"0x([A-Fa-f0-9]{2})\b", upcase_text))
assert len(UPCASE) == 5836


def checksum(data, width):
    value = 0
    for byte in data:
        value = (((value >> 1) | (value << (width - 1))) + byte) & ((1 << width) - 1)
    return value


class Exfat:
    def __init__(self):
        self.heap = bytearray()
        self.fat = bytearray(FAT_LENGTH * SECTOR)
        struct.pack_into("<II", self.fat, 0, 0xfffffff8, 0xffffffff)

    def add(self, content):
        count = (len(content) + CLUSTER - 1) // CLUSTER
        if not count:
            return 0
        start = len(self.heap) // CLUSTER + 2
        for i in range(count):
            struct.pack_into("<I", self.fat, 4 * (start + i),
                             start + i + 1 if i + 1 < count else 0xffffffff)
        self.heap.extend(content)
        self.heap.extend(bytes(count * CLUSTER - len(content)))
        return start

    def directory(self, path, prefix=b""):
        entries = bytearray(prefix)
        for item in sorted(path.iterdir()):
            is_dir = item.is_dir()
            if is_dir:
                start, size = self.directory(item), CLUSTER
            else:
                content = item.read_bytes()
                start, size = self.add(content), len(content)
            name = item.name
            assert name.isascii() and len(name) <= 255
            encoded = name.encode("utf-16le")
            pieces = (len(name) + 14) // 15
            entry = bytearray((pieces + 2) * 32)
            entry[0:2] = bytes((0x85, pieces + 1))
            struct.pack_into("<H", entry, 4, 0x10 if is_dir else 0x20)
            for stamp in (8, 12, 16):
                struct.pack_into("<I", entry, stamp, 0x00210000)
            entry[32:34] = b"\xc0\x01"
            entry[35] = len(name)
            struct.pack_into("<H", entry, 36, checksum(name.upper().encode("utf-16le"), 16))
            struct.pack_into("<Q", entry, 40, size)
            struct.pack_into("<IQ", entry, 52, start, size)
            for i in range(pieces):
                offset = (i + 2) * 32
                entry[offset] = 0xc1
                piece = encoded[i * 30:(i + 1) * 30]
                entry[offset + 2:offset + 2 + len(piece)] = piece
            struct.pack_into("<H", entry, 2, checksum(entry[:2] + entry[4:], 16))
            entries.extend(entry)
        assert len(entries) < CLUSTER
        return self.add(entries.ljust(CLUSTER, b"\0"))

    def build(self, tree):
        bitmap_len = (CLUSTERS + 7) // 8
        bitmap = self.add(bytes(bitmap_len))
        upcase = self.add(UPCASE)
        label = bytearray(32)
        label[:2] = b"\x83\x07"
        label[2:16] = "BASICOS".encode("utf-16le")
        alloc, table = bytearray(32), bytearray(32)
        alloc[0], table[0] = 0x81, 0x82
        struct.pack_into("<IQ", alloc, 20, bitmap, bitmap_len)
        struct.pack_into("<I", table, 4, checksum(UPCASE, 32))
        struct.pack_into("<IQ", table, 20, upcase, len(UPCASE))
        root = self.directory(tree, label + alloc + table)
        used = len(self.heap) // CLUSTER
        assert used < CLUSTERS
        for i in range(used):
            self.heap[(bitmap - 2) * CLUSTER + i // 8] |= 1 << (i % 8)
        boot = bytearray(SECTOR * 12)
        boot[:11] = b"\xeb\x76\x90EXFAT   "
        struct.pack_into("<QQIIIIIIHH", boot, 64, SYSTEM, VOLUME_SECTORS, FAT_START,
                         FAT_LENGTH, HEAP, CLUSTERS, root, 0x42415349, 0x0100, 0)
        boot[108:113] = bytes((9, 6, 1, 0x80, used * 100 // CLUSTERS))
        boot[510:512] = b"\x55\xaa"
        for i in range(1, 9):
            boot[(i + 1) * SECTOR - 2:(i + 1) * SECTOR] = b"\x55\xaa"
        value = checksum((byte for i, byte in enumerate(boot[:11 * SECTOR])
                          if i not in (106, 107, 112)), 32)
        boot[-SECTOR:] = struct.pack("<I", value) * (SECTOR // 4)
        return (boot + boot + bytes((FAT_START - 24) * SECTOR) + self.fat +
                bytes((HEAP - FAT_START - FAT_LENGTH) * SECTOR) + self.heap)


directory = Path(sys.argv[1])
mbr = bytearray((directory / "mbr.img").read_bytes())
core = bytearray((directory / "core.img").read_bytes())
fat = (directory / "fat.img").read_bytes()
assert len(mbr) == SECTOR and mbr[510:] == b"\x55\xaa"
core_sectors = (len(core) + SECTOR - 1) // SECTOR
assert 1 < core_sectors < BOOT - 1 and len(fat) == (SYSTEM - BOOT) * SECTOR
struct.pack_into("<Q", mbr, 0x5c, 1)
mbr[440:444] = b"ORUX"
mbr[446:510] = bytes(64)
for i, (kind, start, length) in enumerate(((0xef, BOOT, len(fat) // SECTOR),
                                          (0x07, SYSTEM, VOLUME_SECTORS))):
    struct.pack_into("<B3sB3sII", mbr, 446 + 16 * i, 0x80 if i == 0 else 0,
                     b"\xfe\xff\xff", kind, b"\xfe\xff\xff", start, length)
core[488:500] = bytes(12)
struct.pack_into("<QHH", core, 500, 2, core_sectors - 1, 0x820)
prefix = (mbr + core).ljust(BOOT * SECTOR, b"\0")
prefix[(BOOT - 1) * SECTOR:(BOOT - 1) * SECTOR + 8] = b"BASICCFG"
image = prefix + fat + Exfat().build(directory / "tree")
language = image.index(b"set orxlang=tr\n") + len(b"set orxlang=")
keyboard = image.index(b"set orxkeys=us\n") + len(b"set orxkeys=")
assert language % SECTOR != 511 and keyboard % SECTOR != 511
assert len(image) % SECTOR == 0 and len(image) <= DISK_SECTORS * SECTOR

with (directory / "system.img").open("wb") as output:
    output.write(image)
    output.truncate(DISK_SECTORS * SECTOR)

# The unwritten tail is the unallocated exFAT heap. Every metadata sector is copied.
header = struct.pack("<8sIIII", b"ORUXINST", len(image) // SECTOR, language, keyboard, DISK_SECTORS)
Path(sys.argv[2]).write_bytes(header.ljust(SECTOR, b"\0") + image)
