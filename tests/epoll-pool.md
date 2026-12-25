# On-demand epoll descriptor watch groups

The previous kernel statically reserved 0xc14000 bytes (12.08 MiB) for
1024 rows of 515 epoll watches, even when no guest was running. Watch rows
are now allocated in four-row groups from the existing bounded reusable
physical allocator. Empty groups are cleared and returned; root-exit
cleanup returns even forgotten descriptors. Row IDs, capacity, per-FD
semantics, fork copy, dup and release behavior are unchanged.

The x86-64 linked static group registry is 4096 bytes instead of 12.08 MiB.
The real guest creates 40 epoll descriptors, adds a pipe watch to each,
checks every event, duplicates an epoll, forks and checks inherited watch
state, closes/reuses half the descriptors, deletes a watch and intentionally
leaves a separate set open at exit. Two consecutive root invocations passed
and each reported a peak of 1344 KiB and zero live groups after cleanup.
A separate actual UDP/pipe poll/epoll readiness test passed with a peak
of 64 KiB and zero live groups. Both kernel builds, verify-native, native
Debian wc/od, parallel isolation, Rust, huge-page, watchdog, RAMZIP and
UNIX message timeout regressions passed.

The measured saving is static kernel memory for the epoll facility, not
a claim that complete BasicOS LXQt idle RAM is already below Debian LXQt.
