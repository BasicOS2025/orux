# Bounded scheduled-process physical spill working set

A real 5 GiB VirtualBox Chrome session loaded a YouTube watch page and
showed the player thumbnail and controls. During buffering the renderer
had allocated exactly 32 independent spill extents (256.53 MiB of real
capacity); a subsequent normal 48 KiB `mprotect` commit returned ENOMEM
and the renderer exited. The pre-existing fixed extent limit of 32 can
reject ordinary application growth even when independent physical RAM
remains.

Allow up to 64 tracked extents per scheduled address space. This only
expands metadata: it does not preallocate 512 MiB, authorize access to
another process's pages, or relax the existing physical-memory admission,
root reserve, mapping permissions, or pin/reclaim checks. An allocation
still fails if the physical reserve or metadata limit is reached. The
64-bit diagnostic linked BSS grew by 4096 bytes, not hundreds of MiB.

## Reproduction and validation

Build the original, ordinary application fixture (requires the existing
matching glibc interpreter on the disposable test disk):

```sh
gcc -nostdlib -fPIE -pie -Wl,--dynamic-linker=/lib64/ld-linux-x86-64.so.2 \
  -DCOMMIT_CHUNKS=96 tools/spill-pressure-probe.S -o spill-pressure.elf
```

Boot a disposable 2048 MiB BasicOS VM and run the ELF. The parent launches
two scheduled children in sequence; each commits 8 MiB anonymous chunks,
checks zero-fill and distinct boundary data, verifies all previous data,
and unmaps the full region. The second child verifies capacity can be
reused. Expected `SPILL_PRESSURE_DATA_OK` and shell exit 0.

The old 32-extent kernel passed an 80-chunk control and rejected 96,
104 and 112 chunks after exactly 32 extents. The 64-extent diagnostic
passed all four workloads on two successive child runs (25, 41, 49, and
57 spill extents per child respectively). With
`-DCOMMIT_CHUNKS=128 -DEXPECT_DENIAL`, the 1024 MiB VM rejected further
commit at the physical reserve, and the 2048 MiB VM rejected at 64 extents.
Both verified previously committed data, unmapping and repeated child
execution. The admission limits remain intentional. No real YouTube
video playback is claimed from these tests.
