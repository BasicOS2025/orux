# On-demand synchronous fork page tables

The supervisor-only scratch alias used by synchronous fork previously
reserved 1536 page-table pages globally (6 MiB) for its maximum 3 GiB
mapping. Allocate exactly the required number of 4 KiB tables from
the existing reusable physical pool. A bounded 512 MiB fallback view
retains a static 1 MiB table reserve if the pool is exhausted.
Reserve all guest physical backing (including the COW copy pool) before
allocating page tables, and reverse the backing reservation if map
creation fails. Remove the directory entries and flush CR3 before
returning page-table memory.

The x86-64 BSS reduction is 5,242,880 bytes (5 MiB), with linked
kernel BSS 76,791,808 bytes. Real QEMU guests at 1024 and 4096 MiB
each ran two sequences of three forks borrowing 522 MiB from a
520 MiB low anonymous mapping. Each fork used and returned 1080 KiB
of page tables, copied nine private pages, checked child writes and
unchanged parent data, and exited zero. Both guests also ran two
real immutable 20 MiB ELF prefix forks, each allocating/returning
176 KiB of page tables and preserving private data separation.
Private madvise and scheduled fork/exec/reap passed. Both kernels
and verify-native passed. This is static kernel memory reduction,
not the total LXQt idle measurement.
