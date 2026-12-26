# Pressure-only nested snapshot cloning

A COW descendant can fork again without a full private extent when memory
pressure would otherwise reject the fork, provided its original borrowed
extent remains intact and all dirty pages fit in the new private pool. The
new child retains the original contiguous physical source (or immutable
prefix plus contiguous original tail); it copies inherited dirty pages,
leaving at least 4 MiB of additional COW capacity. Any new low extent of
the immediate parent (up to 64 MiB, within its existing mapped private
capacity) is charged to and copied into the new child's private arena in
addition to its new growth headroom. The child's high private backings
are also copied. It never borrows the immediate parent's private arena,
including its dirty-page pool. Other cases fall back to the existing
full-copy path. The original backing remains pinned until all borrowers
finish.

## Guest regression probe

Build the x86-64 PIE with a real ELF interpreter:

```sh
gcc -nostdlib -fPIE -pie -Wl,--dynamic-linker=/lib64/ld-linux-x86-64.so.2 \
    -DREBORROW_PRESSURE_FOUR tools/cow-reborrow-probe.S -o reborrow-pressure.elf
```

Add `-DREBORROW_ORIGIN_EXIT` or `-DREBORROW_PARENT_EXIT` separately
for the two lifetime variants. Add `-DREBORROW_PARENT_GROWTH` for new
private low bytes (2 MiB by default; `-DREBORROW_GROWTH_BYTES=4096` or
`25165824` exercise 4 KiB or 24 MiB). Add
`-DREBORROW_PARENT_HIGH` for an additional 16 MiB high private mapping.
Install the executable and the actual glibc interpreter into a disposable BasicOS test disk and run the probe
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

## Grown snapshot regression

The previous no-growth-only snapshot path rejected the real 2 MiB grown
probe in a 1024 MiB guest with errno 12 despite 247 MiB root free. The
revised path copied the parent's new 2048 KiB tail and two dirty pages;
the pressure, origin-exit and immediate-parent-exit variants all passed
with zero live alias page-table KiB at exit. The no-growth, 4 KiB growth,
24 MiB growth and 2 MiB growth plus 16 MiB private high mapping probes
also passed with exit status 0. Parent and grandchild touched different
values at both ends of each new private range. These results establish
the isolated memory behavior, not the cause or resolution of a full
browser failure.

A second pressure probe uses `-DREBORROW_BROWSER_GEOMETRY` together
with `-DREBORROW_PRESSURE_FOUR -DREBORROW_PARENT_GROWTH
-DREBORROW_GROWTH_BYTES=1048576`. It creates 40 MiB private high
backing in the original parent and writes to dozens of borrowed pages
before the second fork. In a 1224 MiB guest the previous kernel rejected
the fork with 207 MiB root free, 41 MiB high private backing and errno 12.
The revised kernel copied 57 dirty pages and 1024 KiB new low memory,
allocated 106 MiB for the child's private extent, and passed the full
isolation probe with exit 0. The 1280 MiB guest passed too. This deliberately
approximates the measured browser allocation pressure without claiming
to reproduce the browser itself.

## Real Chromium startup observation

With Chrome 159 in the same real 4 GiB LXQt guest, the earlier kernel
rejected PID 24's nested fork with 207 MiB root free and 42 MiB private
high backing. The revised kernel logged 434060 KiB low used versus
434044 KiB original borrowed, copied 56 inherited dirty pages and 16 KiB
of new private low data, and allocated the child a 122 MiB private
extent. The browser continued processing IPC and DNS activity beyond
the previous failure without that ENOMEM/fault in the observed window.
This is evidence for the actual fork correction, not proof of a
displayed browser window or a loaded website.

## Preserve headroom before a full copy consumes it

The full-copy minimum may fit even though the preferred allocation
would consume the room required for another child. The selection now
also prefers an eligible nested snapshot when a full preferred copy
cannot leave an additional 96 MiB above the existing supervisor
reserve and no sufficiently large high or retired arena is available.
Source validation, dirty/new-low copying and the existing COW and root
reserve checks remain unchanged.

In the real 1360 MiB geometry fixture, with 343 MiB root free and a
128 MiB root reserve, the old path used 215 MiB of private memory.
The new selection used 122 MiB, saving 93 MiB, and the isolation test
exited 0. At 1536 MiB (519 MiB root free) the normal 266 MiB full copy
remained in use and passed. The tighter 1224 MiB geometry case and the
grown-parent/grown-origin exit cases also passed. This tests the
allocation policy; the separate constrained browser admission budget
still requires an actual browser continuation test.
