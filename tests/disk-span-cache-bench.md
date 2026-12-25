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
