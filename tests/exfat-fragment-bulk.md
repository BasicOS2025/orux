# Fragment-aware exFAT bulk reads

A FAT-chained file is not necessarily scattered into one-cluster fragments.
The reader validates every adjacent FAT transition and combines initialized,
sector-aligned portions into bounded transfers (up to 8192 sectors).
An unaligned head or tail remains a single-sector copy. Transfers stop before
nonconsecutive links, invalid chains or uninitialized regions; the controller
still chooses its actual supported maximum (2 MiB default SATA).

Run `python3 tests/exfat-fragment-bulk.py`. The test constructs an actual
8 KiB-cluster image in a temporary directory; FAT remapping exists only in a
test read overlay. Its 8 MiB file is arranged as four noncontiguous 2 MiB
runs. Against the original V143 reader, the host-side filesystem callback
counts were 16,396 single-sector calls (including FAT), versus 12 FAT
single-sector reads plus four 2 MiB reads after the change. All bytes match.
The same fixture checks 460 aligned/unaligned and cross-run ranges, zeroed
uninitialized tails, and rejection of actual I/O errors and broken FAT links.
Both 32- and 64-bit exFAT kernel objects compile; the native host suite passes.

This is a measured filesystem read-path improvement, not the total VM boot
time, physical controller command count, or a guarantee of faster Chrome.
