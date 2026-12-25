# Disk read-span metadata scan

The bulk read merger checks whether sectors are already cached, bridging only
short cached islands. Previously this repeated the same four-way raw folio
lookup for every sector. Querying an eight-sector validity mask once per
aligned folio preserves the original miss span and error retry boundary, and
avoids raw lookups for the other seven sectors. Packed entries are still
checked individually for missing raw bits. No cache capacity or controller
transfer limit is changed.

Run the policy equivalence and cache-metadata microbenchmark:

```sh
gcc -O2 -std=c11 -Wall -Wextra -Werror tests/disk-read-span.c -o /tmp/span-test
/tmp/span-test
gcc -O2 -ffunction-sections -fdata-sections -Isrc -Isrc/compat -Ibuild/res \
    tests/disk-span-cache-bench.c -Wl,--gc-sections -o /tmp/span-bench
/tmp/span-bench
```

On the development host, 10,000 varied aligned and unaligned cache layouts
matched the original policy, and 128 positions in each of four real cache
layouts matched both the resulting read length and first contiguous miss
boundary. The 24 alternating measurements (each 1,200 calls) totaled 492.134
ms baseline and 318.009 ms masked (35.4% shorter metadata scan). This is a
host microbenchmark, not a claim about guest boot or storage throughput.
Both freestanding disk objects (32 and 64 bit) compiled with warnings as
errors, and the full `make verify-native` suite passed.

## Actual guest regression

Both complete kernels linked with Rust 1.101.0 and the full native test
suite passed. Ten alternating fresh QEMU 10.0.13 x86-64 TCG runs used the
same 1536 MiB guest, 2 CPUs, 8 KiB exFAT-cluster disposable disk, 2 MiB
maximum SATA transfer, and 4 MiB raw cache. Each real guest read a 32 MiB
file twice using eight 4 MiB read calls per pass through the Linux ELF ABI.
All 20 passes returned the expected digest `2e4c6a60bbde0325`; all ten
guest processes exited zero.

| Run | Prior scan cold/repeat (ms) | Masked scan cold/repeat (ms) |
|---:|---:|---:|
| 1 | 134 / 121 | 111 / 113 |
| 2 | 140 / 133 | 150 / 126 |
| 3 | 140 / 143 | 145 / 132 |
| 4 | 156 / 144 | 134 / 124 |
| 5 | 145 / 143 | 143 / 156 |
| median | 140 / 143 | 143 / 126 |

Cold results are effectively unchanged. The repeat median is 11.9% shorter
but samples overlap, so this evidence is a regression/integrity check and
a modest observed improvement, not an established full desktop speedup.
All runs report identical backend and bulk sector counts and controller
commands. Two attempted 4096 MiB expanded-cache variants did not establish
a consistent improvement; not included in the comparison.
