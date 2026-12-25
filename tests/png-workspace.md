# On-demand PNG snapshot decoding scratch

The legacy Ozone diagnostic PNG path previously reserved 7 MiB of static
scanline and compressed-data buffers even if no PNG was ever decoded.
Validate every chunk and CRC first, allocate only the page-rounded
scanline and IDAT payload size, then copy/decompress, verify Adler-32 and
filters, present the pixels, and clear/release the workspace on every
outcome. At low physical memory a bounded 256 KiB fallback supports
small snapshots; a larger snapshot without adequate backing fails safely.
This does not alter the native Wayland frame path, Chrome sandbox, or
supported maximum PNG dimensions.

`python3 tests/png-workspace.py` runs the actual decoder, CRC and puff
implementation. It verifies every sample of both RGB and RGBA images
through all five filters and multiple IDAT chunks; rejects invalid CRC,
truncation, Adler and filter; tests allocation refusal and fallback
reuse. All five valid presentation calls were correct; the allocator
observed five allocations and five releases (peak 3,186,688 bytes).
Now included in `make verify-native`, which passed alongside clean
32-bit and 64-bit kernel builds with Rust 1.101.0.

Actual BasicOS guest: compile `tests/png-workspace-guest.c` dynamically and
stage it as `/apps/png-writer.elf`. Stage trusted matching Debian glibc
and three PNG fixtures: RGB 800x600 `/apps/png-large.png`, RGB 67x41
`/apps/png-small.png` (both solid RGB 42,120,180), and a copy of the
small fixture with its final CRC byte flipped `/apps/png-bad.png`.
Run twice in a 1024 MiB guest and in a 96 MiB guest, respectively:

```
run /apps/png-writer.elf --ozone-dump-file=/tmp/basicos-png-probe
run /apps/png-writer.elf --ozone-dump-file=/tmp/basicos-png-probe small
```

All four invocations exited zero; exactly eight valid PNG frame
notifications (four per guest) and none for the four damaged files.
The test is a synthetic diagnostic writer, not actual Chrome UI.

x86-64 kernel BSS shrank from 68,931,584 to 61,853,696 bytes (6.75 MiB
removed). The full text+data+BSS is 66,337,149 bytes (~63.26 MiB).
Both real guests' in-kernel `free` report measured the **kernel plus
modules** at 64,788 KiB (63.27 MiB). This meets 64 MiB for the kernel
footprint, not for the complete idle LXQt session or running browser.
