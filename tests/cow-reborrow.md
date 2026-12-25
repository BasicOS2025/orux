# Pressure-only nested snapshot cloning

A COW descendant can fork again without a full private extent when memory
pressure would otherwise reject the fork, provided its original borrowed
extent is unchanged and all dirty pages fit in the new private pool. The
new child retains the original contiguous physical source (or immutable
prefix plus contiguous original tail); it copies inherited dirty pages,
leaving at least 4 MiB of additional COW capacity. It does not borrow the
immediate parent's fragmented dirty-page pool. Other cases fall back to
the existing full-copy path. The original backing remains pinned until
all borrowers finish.

## Guest regression probe

Build the x86-64 PIE with a real ELF interpreter:

```sh
gcc -nostdlib -fPIE -pie -Wl,--dynamic-linker=/lib64/ld-linux-x86-64.so.2 \
    -DREBORROW_PRESSURE_FOUR tools/cow-reborrow-probe.S -o reborrow-pressure.elf
```

Add `-DREBORROW_ORIGIN_EXIT` or `-DREBORROW_PARENT_EXIT` separately
for the two lifetime variants. Install the executable and the actual
glibc interpreter into a disposable BasicOS test disk and run the probe
with 1024 MiB guest RAM. The pressure case uses six live sibling
snapshots, writes to inherited and untouched pages, then verifies each
process's independent view. The origin-exit variant reaps the original
ancestor before releasing the grandchild; the parent-exit variant reaps
its immediate parent and forks a replacement sibling before release.
Expected marker: `COW_REBORROW_ISOLATION_OK` and exit status 0.

## Observed tests

- Old kernel: split-origin pressure case rejected the nested fork with
  errno 12 (ENOMEM) with 245 MiB root arena free.
- New kernel: pressure, origin-exit and parent-exit cases each passed
  three separate 1024 MiB QEMU guest runs. Nested fork borrowed 194 MiB,
  allocated an 81 MiB private pool, and copied two inherited dirty
  pages. Every run finished with zero live alias page-table KiB.
- Contiguous-origin case also passed in 1024 MiB.
- Previously existing multi-split COW (1536 MiB), grandchild COW and
  nested COW supervisor probes (2048 MiB) passed.
- 32/64-bit kernel builds and verify-native passed.

These are actual isolated kernel regression probes, not a full Chrome
launch or browser memory usage measurement.
