# Demand-allocated supervisor alias page tables

Scheduled ELF copy-on-write aliases formerly reserved 12288 static 4 KiB
page tables (48 MiB), plus a row-ID registry, regardless of whether any
alias was live. The same 12288-row bound is retained, but each active
alias now obtains its contiguous page-table storage from the existing
bounded physical allocator. Removing the alias clears its supervisor
page directory and flushes address translations before clearing and
releasing the page-table backing.

The linked static 48 MiB table array and row-ID registry are removed.
Actual multiple-child COW stress tests on 2048 and 5120 MiB QEMU guests
reported a peak of 1160 KiB of live page-table backing, followed by
BASICOS_ALIAS_PT_LIVE_KIB 0. Multiple split COW, nested COW supervisor,
and alias fork all passed in each guest. The separately recompiled
shared-prefix test failed on both the old and new kernels with the same
exit status, so that test is not claimed as passed. Both kernel builds,
verify-native, native Debian wc/od, isolated parallel processes, Rust,
huge-page fixture, private futex, epoll fork/dup/reuse, UDP readiness,
watchdog and RAMZIP passed.

This removes a fixed kernel memory reservation; actual per-workload
allocations are still charged. It is not a whole-desktop Debian RAM
comparison.

## Reserve capacity for live allocator metadata under pressure

The persistent low physical pool was only 16 MiB even on large workspaces.
On a 1224 MiB isolated QEMU guest, six COW siblings and a normal temporary
file exhausted that pool while the root arena still held 211 MiB. The
next nested fork needed 568 KiB of alias page tables; only 468, 340, 212,
or 84 KiB remained in the pool in four repeatable cases. All four forks
failed with ENOMEM. The unmodified control (6272 KiB temporary file) passed.

The new policy retains the original budgets below a 1 GiB physical
workspace, reserves 32 MiB starting at 1 GiB and 48 MiB starting at 2 GiB.
The reservation is bounded, does not zero or pre-touch idle pages, and
reduces the general workspace by the exact reserved amount. The 128 MiB
shared allocator quota, mapping permissions and process isolation stay
unchanged. This is a capacity trade-off, not a claimed reduction in total
physical memory consumption.

Run the existing COW reborrow fixture with
`-DREBORROW_PRESSURE_FOUR -DREBORROW_BROWSER_GEOMETRY
-DREBORROW_PARENT_GROWTH -DREBORROW_GROWTH_BYTES=1048576` and
`-DEXTRA_POOL_PRESSURE_BYTES=6553600` (6400 KiB), `6684672` (6528 KiB),
`6815744` (6656 KiB), or `6946816` (6784 KiB). Use a disposable guest disk
and 1224 MiB RAM; the temporary file remains open for the fork. Expected
markers are `POOL_PRESSURE_FILE_OK`, `COW_REBORROW_ISOLATION_OK`,
`BASICOS_ALIAS_PT_LIVE_KIB 0`, and exit 0. Each case is a separate VM boot.
The four cases passed the larger-pool diagnostic, with 195 MiB root
workspace still free before the final fork; 1224/1280 MiB no-file controls
and a 5120 MiB pressure case passed as well.

A visible 5 GiB VirtualBox test of the diagnostic build reached the
actual YouTube watch page and rendered the player's thumbnail and controls;
its subsequent buffering was not confirmed as video playback. This is
not a claim that all browser or video behavior is fixed.
