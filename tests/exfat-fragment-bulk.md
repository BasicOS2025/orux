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

## Real VM result

After the host verification, both kernels and `make verify-native` were
built successfully with Rust 1.101.0. QEMU 10.0.13 x86-64 TCG, 1024 MiB, two
CPUs, same disposable exFAT image, same 2 MiB read requests. The file's actual
exFAT directory stream is FAT-chained and its actual FAT is arranged in four
2 MiB runs, not an overlay during the VM test. The same static guest
`tests/exfat-fragment-guest.c` verified every cluster's first and last bytes,
and 64 full 4 KiB cross-run reads. All six runs exited zero with matching
checksum 261120. Guest elapsed time for 8 MiB scan, baseline V143 versus
new V145:

| run | V143 | V145 |
|---|---:|---:|
| 1 | 116 ms | 46 ms |
| 2 | 173 ms | 57 ms |
| 3 | 102 ms | 60 ms |
| median | 116 ms | 57 ms |

Actual controller command delta for the complete test was 154 vs 105 in
each run. Actual bulk sectors after the complete test were 1,353 vs 17,756.
Total backend sectors were unchanged: the gain is batching, not silently
skipping disk reads. This benchmark isolates the fragmented file workload;
it does not establish a 51% improvement in total desktop boot latency.
