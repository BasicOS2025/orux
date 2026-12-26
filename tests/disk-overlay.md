# Folio-level merged-read cache overlay

The merged-read path overlays cached sectors onto fresh bulk controller
bytes. It now looks up each 4 KiB raw folio once and copies contiguous
valid runs directly; absent raw sectors still use the packed cache. A
failed packed decode leaves the fresh controller bytes unchanged. The
hit bitmap and raw/packed hit counters retain their per-sector meaning.

The host regression `tests/disk-overlay-bench.c` compares the former
sector-by-sector implementation with the current overlay against four
mixed raw/packed cache patterns, including unaligned requests and holes.
It checks all returned bytes, hit bits and counters. Run it with:

```sh
gcc -O2 -ffunction-sections -fdata-sections -Isrc -Isrc/compat -Ibuild/res \
    tests/disk-overlay-bench.c -Wl,--gc-sections -o /tmp/disk-overlay-bench
/tmp/disk-overlay-bench
```

Across 24 alternating
120-iteration samples of 2 MiB each, aggregate host time was 232.810 ms
for the old path and 169.609 ms for the new path (27.1% less CPU-path
elapsed time). A subsequent full repetition returned 234.675 ms and 165.842 ms. Timing varies across hosts.

For actual guest validation, use the deterministic 32 MiB file described
in `tests/ahci-queue.md`, build `tests/disk-overlay-guest.c` and install
it as `/apps/disk-overlay.elf` in a disposable test image. From the
BasicOS shell run `run /apps/disk-overlay.elf`, then `diskstats`.
Four ranges are seeded with alternating 4 KiB reads before being read
in single 2 MiB requests. Every 64-bit word is checked. In alternating
QEMU q35/TCG runs (1536 MiB, 2 CPUs, AHCI, snapshot, network disabled):

| Path | Total four 2 MiB merged reads | Digest | Result |
|---|---:|---|---|
| Previous | 31 ms | 2241dec284e22325 | Exit 0 |
| Current | 28 ms | 2241dec284e22325 | Exit 0 |
| Previous | 25 ms | 2241dec284e22325 | Exit 0 |
| Current | 28 ms | 2241dec284e22325 | Exit 0 |

All four runs reported identical disk metrics (12,216 raw hits, 104
packed hits, 28,993 backend sectors and 1,127 controller read commands).
Both freestanding x86 kernel builds and the full `make verify-native` suite succeeded. The host microbenchmark
shows reduced software overhead, but the guest timings are effectively
unchanged; no whole-desktop or physical-disk speedup is claimed.
