# NVMe bounded queue batching

The previous driver advertised a 16-entry ring but waited for the same
command immediately after every SQ doorbell. It also used a single 4 KiB
bounce page and exposed only 8 sectors per block-layer call.

The new I/O ring uses `min(CAP.MQES + 1, 64)` entries and leaves one SQ
entry free. Admin is still capped at 16. A contiguous block read is split
into up to 63 independently addressed 4 KiB requests, each with its own
page-aligned PRP1 buffer. All requests are posted before one SQ doorbell;
CQ status phase, SQID, CID range/duplicates and SQ head are checked.
Completions may arrive out of order. The CQ doorbell advances by the
group consumed. All submitted requests must complete successfully before
any data is exposed to the caller. A status error is drained; an invalid
completion, fatal controller status or timeout poisons the transport
without reallocating its DMA buffers. Writes and flush remain ordered
single commands. A low-depth controller automatically uses fewer in-flight
commands (down to one), preserving the old 4 KiB transfer limit at depth 2.

At the maximum depth the actual block-layer bulk limit becomes 504
sectors = 252 KiB. Added fixed kernel BSS is 252 KiB (63 bounce pages).
No common block-device API changes are required. This is not a multi-
namespace or multi-controller driver and does not claim increased
physical hardware performance without further measurements.

Host ring test:

```sh
gcc -std=c11 -Wall -Wextra -Werror -O2 tests/nvme-queue.c -o /tmp/nvme-queue
/tmp/nvme-queue
```

Covers CAP depth fallback, 63 outstanding, CID wrapping, reversed
completion order, duplicate/incorrect completion rejection, nonzero
status draining and phase wrap. Both freestanding kernel variants compile
with -Werror.

Actual VM verification: prepare a disposable disk image with a
4 MiB `/usr/share/basicos-nvme-probe.bin` of little-endian 64-bit words
`(i * 0x9e3779b97f4a7c15 + 0x123456789abcdef0) mod 2^64`, and compile
`tests/nvme-bulk-guest.c` as an x86-64 Linux ELF
`/apps/nvme-bulk.elf`. The test reads the complete file twice and validates
every word, EOF and eight unaligned 8191-byte ranges each pass. Boot the
kernel ISO in QEMU q35 with 1024 MiB, `-snapshot -nic none`, a raw disposable
fixture attached via `-drive if=none,id=sys,format=raw,file=fixture.img
-device nvme,drive=sys,serial=BASICOS-NVME-FIXTURE,mqes=2047`.
Then run `run /apps/nvme-bulk.elf`.

Actual QEMU isolated runs with the same non-NVMe kernel object snapshot,
same 1 GiB guest and same disposable filesystem image:

| Driver / CAP.MQES | SQ/CQ depth | Outstanding | Sectors/batch | Cold/warm sequential I/O |
| --- | ---: | ---: | ---: | ---: |
| Original / 2047 | 16 | 1 | 8 | 1084 / 13 ms |
| Final / 2047 | 64 | 63 | 504 | 26 / 11 ms |
| Final / 15 | 16 | 15 | 120 | 38 / 21 ms |
| Final / 1 | 2 | 1 | 8 | 128 / 5 ms |

Every run passed both full 4 MiB passes and every unaligned probe,
with exit 0. The default final driver printed
`NVME_MAX_BATCH_OK depth=64 outstanding=63 sectors=504`.
The 15-entry and single-entry variants demonstrate the actual
CAP-driven fallback rather than assuming capacity. An earlier
otherwise-identical candidate gave 23/8 ms on the same workload.

The cold 1084-to-26 ms result is a single paired VM workload; both
queue batching and changed completion polling can contribute.
Warm-cache timing varies. It is not a measured boot-time or physical
NVMe throughput improvement. No hardware timeout/fatal injection was
performed; the unit test verifies malformed/status completions and
the driver conservatively poisons the controller and retains its
static DMA pages on runtime timeout/fatal.
