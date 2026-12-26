# Bounded NTFS MFT and run caching

This change is independent of the system volume's exFAT path. External
NTFS files currently enter through drive_open / drive_at / drive_read.
The driver retains four lazily populated, handle-identity keyed data
record/run entries (about 20 KiB total) and a decoded MFT prefix map. A
fixed 32-run prefix and a tail cursor use the cached complete mapping
pairs for highly fragmented streams. Mount generations reject stale
handles; writes invalidate before I/O, even if a write subsequently fails.
Only same-size existing-file writes are supported; sparse/uninitialized
read tails return zero and unsupported compressed/encrypted and attribute
list streams are rejected. Aligned reads use the block device's existing
bulk API and limit, never crossing a mapping-pair run boundary. No
assumption is made about an arbitrary block-device's physical DMA limit.
An external volume changed by another writer must be unmounted/remounted;
this driver does not implement concurrent external NTFS metadata updates.

## Host correctness and comparative read counts

Run from repo root (replace temporary directory as appropriate):

    mkdir -p /tmp/ntfs-cache-test
    python3 tests/ntfs-cache-fixture.py /tmp/ntfs-cache-test/disk.raw
    cp /tmp/ntfs-cache-test/disk.raw /tmp/ntfs-cache-test/mutated.raw
    gcc -O2 -Wall -Wextra -Werror -Isrc tests/ntfs-cache.c src/ntfs.c -o /tmp/ntfs-cache-test/check
    /tmp/ntfs-cache-test/check /tmp/ntfs-cache-test/mutated.raw
    gcc -O2 -Wall -Wextra -Werror -Isrc tests/ntfs-cache-bench.c src/ntfs.c -o /tmp/ntfs-cache-test/bench
    /tmp/ntfs-cache-test/bench /tmp/ntfs-cache-test/disk.raw

The generated 32 MiB fixture is a minimal synthetic NTFS parser test
volume, not a full Windows-mountable volume. It contains actual NTFS
BPB/FILE records, USA fixups, mapping pairs (including backward signed
LCN deltas), resident data, 40-run fragmented and sparse data, and
malformed/unsupported cases. Host benchmark is against a read-only file
cached by the host OS, not a physical SSD performance claim. The raw and
NTFS paths read the exact same deterministic 4 MiB and compare bytes and
the same FNV-1a hash 0598617bd7e22325. Repeated warm file reads match
raw callback counts; metadata is counted separately.

Existing mkntfs/ntfscp/ntfscat interoperability checks remain available
via tests/ntfs.sh where those host utilities are installed.

## Guest benchmark (test-only recovery ISO)

The test-only include tests/ntfs-cache-guest.inc supplies ntfs_bench(arg).
Copy it into the *disposable* build's src/ and include under x86_64 in
kernel.c before shell_run(). Add an idle-shell-only command:

    #ifdef __x86_64__
    else if (eq(cmd,"ntfsbench")) {
        if (wayland_guest_active()) print("NTFS benchmark needs idle shell.\n");
        else print(ntfs_bench(arg)?"BASICOS_NTFS_GUEST_OK\n":"BASICOS_NTFS_GUEST_FAIL\n");
    }
    #endif

Boot the same baseline and candidate kernel with fresh read-only or
disposable snapshot QEMU disks. The test auto-selects only the 65536-sector
fixture marked BASICOSNTFSBENCH and never writes it. A small idle system
disk may be attached separately. Run ntfsbench baseline on baseline (the
old sparse-run parser did not support the additional sparse check) and
ntfsbench on current. Three alternating 4 MiB raw / drive_read passes
report actual elapsed milliseconds, backend controller read-command
delta, and identical hash halves. The candidate additionally checks the
fragmented/sparse seek path. Compare the same hardware/device interface;
do not infer exFAT boot speed from external NTFS performance.

### Verified QEMU AHCI result

Two separate 512 MiB q35/TCG guests, same controller implementation and
fixture, 4096-sector driver bulk limit, 16 KiB application read chunks.
Each raw/NTFS read returns exactly 4 MiB and FNV-1a
0598617bd7e22325.

| Kernel | Path | elapsed milliseconds (three passes) | controller commands |
|---|---|---|---|
| prior | raw | 41, 42, 44 | 18, 18, 18 |
| prior | NTFS | 1112, 1125, 1151 | 1024, 1024, 1024 |
| cached | raw | 44, 43, 43 | 18, 18, 18 |
| cached | NTFS | 61 (cold), 44, 44 | 20, 18, 18 |

Both guests reported BASICOS_NTFS_GUEST_OK; candidate also verified the
64 actual fragmented/sparse seeks. The warm 4 MiB file path matches raw
controller command count and is within 1 ms of raw timing in this
fixture. The old median NTFS elapsed time was 1125 ms; the new warm
value 44 ms (about 25.6x in this guest workload). This is not a
physical NVMe benchmark or evidence of improved exFAT/LXQt boot.

The host callback-count benchmark independently observed 8,704
prior calls (512 MFT) vs 258 candidate cold (2 MFT) and 256 warm
(0 MFT), same as raw 256 bulk calls. The x86-64 compiled ntfs.o
static BSS changed from 8,368 to 29,200 bytes (+20,832 bytes); the
per-directory-row mount identity is a further small fixed cost.
