#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Build the BasicOS collation asset from Wine 10.0's generated NLS tables."""

import argparse
import lzma
import re
import struct
import uuid
from pathlib import Path


def unpack(data, fmt, offset):
    return struct.unpack_from("<" + fmt, data, offset)


def build(source):
    weights = (source / "sortdefault.nls").read_bytes()
    keys_at, casemap_at, ctypes_at, tables_at = unpack(weights, "4I", 0)
    guid_count, = unpack(weights, "I", tables_at + 4)
    sort_ids = {}
    for index in range(guid_count):
        start = tables_at + 8 + 36 * index
        sort_ids[uuid.UUID(bytes_le=weights[start:start + 16])] = index

    registry = (source / "kernelbase.rgs").read_text()
    sorting = re.search(r"Sorting\s*\{\s*Ids = s '\{([^']+)\}'\s*\{(.*?)\n\s*\}", registry, re.DOTALL)
    if sorting is None:
        raise ValueError("Wine Sorting\\Ids table missing")
    default_sort = sort_ids[uuid.UUID(sorting[1])]
    locale_sorts = {
        name.casefold(): sort_ids[uuid.UUID(guid)]
        for name, guid in re.findall(r"val '([^']+)' = s '\{([^']+)\}'", sorting[2])
    }

    data = (source / "locale.nls").read_bytes()
    base, = unpack(data, "I", 16)
    locale = data[base:]
    ident_count, _, locale_size = unpack(locale, "3H", 0x1E)
    locales_at, = unpack(locale, "I", 0x24)
    name_count, = unpack(locale, "H", 0x28)
    id_index, name_index = unpack(locale, "2I", 0x2C)
    strings_at, = unpack(locale, "I", 0x40)

    def locale_string(index):
        first = strings_at + index * 2
        length, = unpack(locale, "H", first)
        return locale[first + 2:first + 2 + 2 * length].decode("utf-16le").casefold()

    names = {}
    for n in range(name_count):
        name, index, lcid = unpack(locale, "HHI", name_index + n * 8)
        locale_record = locales_at + index * locale_size
        base_name, = unpack(locale, "I", locale_record)
        parent, = unpack(locale, "I", locale_record + 0xB8)
        names[locale_string(name)] = locale_string(base_name if lcid & 0xF0000 else parent)

    def find_sort(name):
        seen = set()
        while name not in seen:
            if name in locale_sorts:
                return locale_sorts[name]
            seen.add(name)
            if not name or name not in names:
                break
            name = names[name]
        return default_sort

    entries = bytearray()
    previous = -1
    for n in range(ident_count):
        lcid, _, name = unpack(locale, "IHH", id_index + n * 8)
        if lcid <= previous:
            raise ValueError("Wine LCID table must be sorted and unique")
        previous = lcid
        entries += struct.pack("<2I", lcid, find_sort(locale_string(name)))

    keys = weights[keys_at:casemap_at]
    tables = weights[tables_at:]
    tables += bytes((-len(tables)) % 4)
    header = struct.pack("<4I", 16 + len(keys), 16 + len(keys) + len(tables),
                         ident_count, default_sort)
    invariant_case = (source / "l_intl.nls").read_bytes()
    uppercase_words, = unpack(invariant_case, "H", 2)
    lower_at = 2 + uppercase_words * 2
    lower_words, = unpack(invariant_case, "H", lower_at)
    if min(uppercase_words, lower_words) < 257 or lower_at + 2 * lower_words > len(invariant_case):
        raise ValueError("Wine case tables are incomplete")
    cases = invariant_case[2:lower_at + 2 * lower_words]
    ctypes = weights[ctypes_at:tables_at]
    idx = unpack(ctypes, "H", 2)[0] + 2
    for code in range(65536):
        high = unpack(ctypes, "H", idx + 2 * (code >> 8))[0]
        low = unpack(ctypes, "H", idx + high + 2 * ((code >> 4) & 15))[0]
        if 4 + 6 * (ctypes[idx + low + (code & 15)] + 1) > idx:
            raise ValueError("Invalid Wine character type index")
    return lzma.compress(header + keys + tables + entries + cases + ctypes, preset=9)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("wine", type=Path, help="folder with sortdefault.nls, locale.nls, l_intl.nls and kernelbase.rgs")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.write_bytes(build(args.wine))
