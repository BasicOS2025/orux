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
