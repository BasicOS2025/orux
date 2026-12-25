# Page-granular raw disk cache

The raw 512-byte sector cache is reorganized into 4 KiB folios with an
eight-sector validity bitmap. Like Linux's page-cache batching
(https://github.com/torvalds/linux/blob/master/mm/readahead.c), sequential
large reads can populate and copy whole valid runs instead of individually
looking up, compressing and inserting each sector. Small metadata reads keep
the existing compressed tier; writes invalidate precisely the affected raw
sector and compressed entry. The raw data budget remains 64 MiB on x86-64
(4 MiB on i386); x86-64 metadata is reduced by 1.75 MiB.

A real guest read 32 MiB twice with eight 4 MiB read syscalls per pass on the
same exFAT test disk in six fresh VM runs. All returned the same sampled
digest. A separate full-content word digest matched the host-computed digest
`d2747fdb3f0f15d0` across all 32 MiB. The optional interpreted BusyBox SHA-256
test timed out before producing a digest; it is not claimed as passed.

| prior 512-byte cache cold/warm (ms) | folio cache cold/warm (ms) |
| ---: | ---: |
| 517 / 491 | 253 / 195 |
| 382 / 406 | 253 / 194 |
| 456 / 469 | 258 / 196 |

Median cold 456 -> 253 ms (-44.5%); median warm 469 -> 195 ms (-58.4%).
Backend sectors after subtracting initial counters: 135104 -> 69952
(-48.2%); controller commands 122 -> 106. Real guest native tools, huge-page
probe, process isolation, Rust, watchdog, RAMZIP and pathname regression passed.
The host raw-cache test verifies holes, writes/invalidation and eviction.

The 4 MiB AHCI option (8192 sectors) was also measured against 2 MiB (4096
sectors) with the same new cache. While it reduced bulk calls from 22 to 14
and controller commands from 114 to 106 including boot, it did not improve
elapsed time consistently (cold median 197/193 ms, warm median 145/184 ms).
Keep the 2 MiB default and 4 MiB selectable rather than permanently reserving
another 2 MiB of DMA memory. The guest read syscall can request 4 MiB and the
controller batches its actual transfers up to the configured limit. This is
a real storage workload benchmark, not a claim about total LXQt boot speed.
