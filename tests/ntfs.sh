#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
set -eu
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
img="$tmp/volume.raw"
truncate -s 64M "$img"
mkntfs -FQ "$img"
printf 'BasicOS test' >"$tmp/text"
truncate -s 8192 "$tmp/data"
ntfscp "$img" "$tmp/text" /test.txt
ntfscp "$img" "$tmp/data" /data.bin
cc -Isrc tests/ntfs.c src/ntfs.c -o "$tmp/check"
"$tmp/check" "$img"
test "$(ntfscat "$img" /test.txt)" = "BasicOS 2026"
printf '*' | dd of="$tmp/data" bs=1 seek=777 conv=notrunc status=none
ntfscat "$img" /data.bin >"$tmp/readback"
cmp "$tmp/data" "$tmp/readback"
