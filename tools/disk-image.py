#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Build a FAT EFI / exFAT system disk and a compact installation payload."""
import argparse
import re
import struct
import mmap
import shutil
import tempfile
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("directory", type=Path)
parser.add_argument("output", type=Path)
parser.add_argument("--system-only", action="store_true")
parser.add_argument("--disk-gib", type=int, choices=(1, 2, 4, 8), default=1)
parser.add_argument("--cluster-kib", type=int, choices=(4, 8, 16, 32), default=32)
parser.add_argument("--production", action="store_true", help="Omit only padded ABI pressure-probe artifacts from image; leave staged tree intact")
args = parser.parse_args()
SECTOR = 512
CLUSTER = args.cluster_kib * 1024
PER_CLUSTER = CLUSTER // SECTOR
CLUSTER_SHIFT = PER_CLUSTER.bit_length() - 1
# The native filesystem cannot yet grow an existing directory. Preserve the
# previous 32 KiB writable directory allocation granularity.
DIR_GRANULE = 32768
PRODUCTION_EXCLUDE = {
    "apps/nested-cow-probe.elf",
    "apps/elastic-cow-probe.elf",
    "apps/multi-split-cow-probe.elf",
    "apps/shared-elf-prefix-probe.elf",
}
BOOT = 2048
SYSTEM = 18432
DISK_SECTORS = args.disk_gib * 1024 * 2048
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
    def __init__(self, tree):
        self.tree = tree.resolve()
        self.heap = tempfile.TemporaryFile()
        self.heap_size = 0
        self.file_bytes = self.file_allocated = self.dir_allocated = self.excluded_bytes = 0
        self.excluded_count = 0
        self.fat = bytearray(FAT_LENGTH * SECTOR)
        struct.pack_into("<II", self.fat, 0, 0xfffffff8, 0xffffffff)

    def reserve(self, size):
        count = (size + CLUSTER - 1) // CLUSTER
        if not count:
            return 0, 0
        start = self.heap_size // CLUSTER + 2
        if start + count > CLUSTERS + 2:
            raise ValueError("exFAT guest filesystem exceeds image capacity")
        for i in range(count):
            struct.pack_into("<I", self.fat, 4 * (start + i),
                             start + i + 1 if i + 1 < count else 0xffffffff)
        self.heap.seek(self.heap_size)
        self.heap_size += count * CLUSTER
        return start, count * CLUSTER

    def add(self, content):
        start, allocated = self.reserve(len(content))
        if allocated:
            self.heap.write(content)
            self.heap.write(bytes(allocated - len(content)))
        return start

    def add_file(self, path):
        size = path.stat().st_size
        start, allocated = self.reserve(size)
        self.file_bytes += size
        self.file_allocated += allocated
        if allocated:
            with path.open("rb") as source:
                shutil.copyfileobj(source, self.heap, 1024 * 1024)
            self.heap.write(bytes(allocated - size))
        return start, size

    def directory(self, path, prefix=b""):
        entries = bytearray(prefix)
        for item in sorted(path.iterdir()):
            is_dir = item.is_dir()
            if args.production and not is_dir and item.relative_to(self.tree).as_posix() in PRODUCTION_EXCLUDE:
                self.excluded_bytes += item.stat().st_size
                self.excluded_count += 1
                continue
            if is_dir:
                start, size = self.directory(item)
            else:
                start, size = self.add_file(item)
            name = item.name
            assert name.isascii() and len(name) <= 255
            encoded = name.encode("utf-16le")
            pieces = (len(name) + 14) // 15
            entry = bytearray((pieces + 2) * 32)
            entry[0:2] = bytes((0x85, pieces + 1))
            struct.pack_into("<H", entry, 4, 0x10 if is_dir else 0x20)
            for stamp in (8, 12, 16):
                struct.pack_into("<I", entry, stamp, 0x00210000)
            # reserve() appends every file contiguously. NoFatChain is valid
            # only for an allocated nonempty stream. Directories keep FAT.
            entry[32:34] = bytes((0xc0, 3 if size and not is_dir else 1))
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
        # A directory spans as many linked clusters as needed. Reserve a
        # terminating zero entry even when its final live entry fills a cluster.
        allocated = ((len(entries) + 32 + DIR_GRANULE - 1) // DIR_GRANULE) * DIR_GRANULE
        self.dir_allocated += allocated
        return self.add(entries.ljust(allocated, b"\0")), allocated

    def build(self, tree, output):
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
        root, _ = self.directory(tree, label + alloc + table)
        used = self.heap_size // CLUSTER
        assert used < CLUSTERS
        bitmap_data = bytearray(bitmap_len)
        for i in range(used):
            bitmap_data[i // 8] |= 1 << (i % 8)
        self.heap.seek((bitmap - 2) * CLUSTER)
        self.heap.write(bitmap_data)
        boot = bytearray(SECTOR * 12)
        boot[:11] = b"\xeb\x76\x90EXFAT   "
        struct.pack_into("<QQIIIIIIHH", boot, 64, SYSTEM, VOLUME_SECTORS, FAT_START,
                         FAT_LENGTH, HEAP, CLUSTERS, root, 0x42415349, 0x0100, 0)
        boot[108:113] = bytes((9, CLUSTER_SHIFT, 1, 0x80, used * 100 // CLUSTERS))
        boot[510:512] = b"\x55\xaa"
        for i in range(1, 9):
            boot[(i + 1) * SECTOR - 2:(i + 1) * SECTOR] = b"\x55\xaa"
        value = checksum((byte for i, byte in enumerate(boot[:11 * SECTOR])
                          if i not in (106, 107, 112)), 32)
        boot[-SECTOR:] = struct.pack("<I", value) * (SECTOR // 4)
        output.write(boot + boot + bytes((FAT_START - 24) * SECTOR) + self.fat +
                bytes((HEAP - FAT_START - FAT_LENGTH) * SECTOR))
        self.heap.seek(0)
        shutil.copyfileobj(self.heap, output, 1024 * 1024)
        self.heap.close()
        print(f"EXFAT_LAYOUT cluster_kib={args.cluster_kib} file_bytes={self.file_bytes} "
              f"file_allocated={self.file_allocated} dir_allocated={self.dir_allocated} "
              f"heap_bytes={self.heap_size} excluded_files={self.excluded_count} "
              f"excluded_bytes={self.excluded_bytes}")


directory = args.directory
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
# Stream large guest files rather than copying the entire image several times in RAM.
system_image = directory / "system.img"
with system_image.open("w+b") as output:
    output.write(prefix)
    output.write(fat)
    Exfat((directory / "tree").resolve()).build((directory / "tree").resolve(), output)
    image_size = output.tell()
    assert image_size % SECTOR == 0 and image_size <= DISK_SECTORS * SECTOR
    output.flush()
    with mmap.mmap(output.fileno(), image_size, access=mmap.ACCESS_READ) as image:
        language = image.find(b"set orxlang=tr\n")
        keyboard = image.find(b"set orxkeys=us\n")
        assert language >= 0 and keyboard >= 0
        language += len(b"set orxlang=")
        keyboard += len(b"set orxkeys=")
        assert language % SECTOR != 511 and keyboard % SECTOR != 511
    output.truncate(DISK_SECTORS * SECTOR)
print(f"IMAGE_PAYLOAD_BYTES={image_size} NOMINAL_IMAGE_BYTES={DISK_SECTORS * SECTOR}")

# Keep the original compact installer payload format by default.
if not args.system_only:
    header = struct.pack("<8sIIII", b"ORUXINST", image_size // SECTOR, language, keyboard, DISK_SECTORS)
    with args.output.open("wb") as output, system_image.open("rb") as source:
        output.write(header.ljust(SECTOR, b"\0"))
        remaining = image_size
        while remaining:
            chunk = source.read(min(remaining, 1024 * 1024))
            if not chunk:
                raise OSError("Unexpected end of system image")
            output.write(chunk)
            remaining -= len(chunk)
