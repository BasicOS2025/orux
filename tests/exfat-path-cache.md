# Bounded whole-path lookup cache

Inspired by Linux VFS directory-entry caching
(https://www.kernel.org/doc/html/latest/filesystems/vfs.html), BasicOS now
caches the complete absolute path alongside its existing per-directory
exFAT lookup cache. This avoids repeated component normalization and lookup
during GUI `access` and `stat` probes. Paths up to 255 bytes use 512 entries;
longer paths still use the existing walk. Entries are keyed by volume and
write/remount epoch. Only a completed directory scan may cache an absence;
transient I/O failures are retried and never become cached missing files.

The host test uses a real disk image with a writable in-memory overlay:
positive/negative hits, malformed path rejection, transient I/O retry and
create/delete invalidation. The component-cache regression still passes.

A real Debian userspace client on BasicOS executed 1536 mixed access/stat
operations on the same exFAT disk, in three fresh QEMU runs:

| prior component cache | added whole-path cache |
| ---: | ---: |
| 799 ms | 760 ms |
| 781 ms | 767 ms |
| 791 ms | 690 ms |

Median 791 ms -> 760 ms (3.9% lower); all six runs exited 0.
This is a pathname microbenchmark, not a complete desktop boot measurement.
