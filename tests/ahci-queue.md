# AHCI queued reads and multi-entry PRDT

The block-layer entry points and 2/4 MiB read-ahead arena remain
synchronous and unchanged. On SATA drives advertising NCQ and LBA48,
the HBA's SNCQ/NCS and drive's IDENTIFY words 75/76 bound the number of
entries to at most eight live tags. A read-many request of at least
512 KiB is partitioned into disjoint, contiguous DMA slices (each slice
may have several physical region descriptors in its own aligned table).
The CPU publishes the tables, sets PxSACT and then PxCI for the entire
batch. It waits until both masks clear and checks errors before copying
the requested bytes to the caller. This implements true queued transfer
without assuming guest virtual addresses are DMA-safe.

Legacy reads still use multi-entry PRDT and their original ATA command
format. ATA28 caps remain 256 sectors, and writes and flushes remain
serialized. Unsupported controllers/drives take the serial path.
NCQ error or timeout disables new queued requests on that port; no
command-state bit is forcibly cleared. A fallback read is only issued
when the HBA reports idle. If another port still owns a live DMA
command, the shared DMA arena cannot be reused. Build with
`-DORUX_AHCI_NO_NCQ` to test the serial multi-PRDT path on an NCQ drive.

## Host policy test

```sh
gcc -O2 -std=c11 -Wall -Wextra -Werror tests/ahci-queue.c -o /tmp/ahci-queue
/tmp/ahci-queue
```

This exhaustively checked all 1–8192 sector requests across depths 0–32,
capability gates, layout and end-of-address-space boundaries, and
exact FPDMA FIS encoding. Both x86 freestanding driver objects
(32/64-bit, 2 MiB) compiled with `-Werror`.

## Disposable actual VM test

A fresh sparse 1 GiB exFAT disk, 8 KiB clusters, contains
`/apps/ahci-queue.elf` built from tests/ahci-queue-guest.c with GCC
`-O2 -Wall -Wextra -Werror -fno-tree-vectorize`, and a 32 MiB
`/usr/share/basicos-ahci-probe.bin` file:

```python
from struct import pack
mask=(1<<64)-1
with open('basicos-ahci-probe.bin','wb') as f:
    for page in range(8192):
        f.write(pack('<512Q',*[
            ((page*512+i)*0x9e3779b97f4a7c15+0x68c27a11ab6de503)&mask
            for i in range(512)
        ]))
```

Boot the kernel ISO in QEMU q35/TCG, 1536 MiB, 2 CPUs, with this image
as an `ide-hd` on the q35 machine's actual AHCI `ide.0` port,
`-snapshot -nic none -serial stdio -display none -monitor none`,
then run `run /apps/ahci-queue.elf` from the kernel shell.
Each of two passes reads 32 MiB via eight 4 MiB syscalls; full word
verification across the first 8 MiB and both ends of every 4 KiB
page verify the expected sampled digest `b3b751ded7bb6325`.

Enable QEMU tracing for `process_ncq_command`,
`execute_ncq_command_read`, `ncq_finish` and
`ahci_populate_sglist` to check actual concurrent outstanding tags
and out-of-order completions (not just a guest message claiming a
queue depth).

Measured fresh QEMU runs (read-only syscall elapsed time; validation
excluded):

| Driver | Pass 0/1 (ms) | Outcome |
|---|---:|---|
| Previous slot 0, single PRD | 88/80 | Correct |
| New serial fallback, multiple PRDs | 79/80 | Correct |
| NCQ, eight tags, multiple PRDs | 88/63 | Correct |
| NCQ with QEMU trace enabled | 83/74 | Correct |

All four tests exited zero. The traced run showed 264 NCQ commands
issued and completed in 33 batches, a peak of eight distinct tags
(0–7) pending simultaneously, and out-of-order completion. No
unfinished or duplicate tags. Guest markers confirmed NCQ batches,
multiple PRDs, and full 4096-sector bulk reads. The measured run
demonstrates correct real hardware-model concurrency; the small
timing sample is insufficient to claim a consistent throughput or
LXQt boot-speed improvement. Physical hardware and real disk
error/timeout recovery remain unverified.

## Adaptive contiguous-read selection

Integrated V177 did render the real LXQt desktop, but the cloud
QEMU boot took 810 s wall versus an earlier V172 test 617 s; the
controller command count grew from 1988 to 3881. Those were separate
TCG runs, not a controlled physical performance result. Contiguous
image reads during the LXQt boot critical path now use multi-entry
PRDT with one command; NCQ remains capability-gated and is calibrated
during normal operation. For four equal maximum-size reads each,
the driver alternates serial/queued actual requested transfers, does
not perform extra reads, and measures elapsed monotonic milliseconds.
Only a clear measured NCQ benefit selects eight-slot queued reads;
ties/unavailable clocks choose serial. The 32-bit recovery path is
conservative serial; `ORUX_AHCI_FORCE_NCQ` can explicitly exercise
queued reads. Error/timeout handling remains unchanged.

Both exact final adaptive QEMU tests exercised eight real tags during
calibration, multiple PRDs and 4096-sector bulk; both chose serial
(serial/queued 6/11 and 6/7 ms). 32 MiB each of two passes returned
the same digest b3b751ded7bb6325 and exit zero, 96/90 and 76/76 ms.
The total controller command count fell from integrated V177's 362
to 159 in both runs. Both freestanding kernels and verify-native
passed. A full desktop boot speedup remains to be measured.

## Device-adaptive queue depth (native probe policy)

The previous bound depended on protocol capacity only. A device's
ATA IDENTIFY word 217 now classifies the medium: 1 is non-rotating,
0x0401–0xfffe is a nominal RPM, and other values are unknown.
Non-removable SSDs may use up to eight hardware-supported slots;
rotating, unknown and removable drives may use at most two.
A drive/HBA lacking NCQ still uses one serial command. Capability
and actual timing calibration are independent gates: even an SSD
uses a single DMA command when measured contiguous batching loses.
There is no Linux udev implementation or synthetic nr_requests
sysfs setting: this is the kernel's real device-probe policy.
IDE (including bus-master DMA) and USB mass storage remain one
command in flight, and NVMe keeps its existing CAP.MQES-bounded ring
(64 entries, at most 63 outstanding, or fewer on limited hardware).
Writes/flushes remain serialized. No extra DMA arena or per-request
allocation is introduced. A VM-reported rotational rating need not
reflect the actual host storage type.

The host test checks all 65,536 rotation-rate words against all
capability depths 0–32, with both removable states; the existing
exhaustive request-layout and FIS/PRDT tests remain intact.
On the 2 MiB default build, separate fresh QEMU q35 snapshot
fixtures ran the same two 32 MiB file read passes (sampled digest
b3b751ded7bb6325):

| QEMU ATA rotation_rate | Effective cap | Trace peak pending tags | Read-only guest pass 0/1 |
| --- | ---: | ---: | ---: |
| 7200 (HDD) | 2 | 2 | 84/91 ms |
| 0 (unknown) | 2 | 2 | 88/84 ms |
| 1 (SSD) | 8 | 8 | 99/83 ms |

Each guest exited zero; NCQ trace issued/completed exactly 8/8,
8/8, and 32/32 commands. Calibration chose SERIAL on all three
(6/9, 5/5, 8/10 ms serial/NCQ). This demonstrates correct native
device-specific limits, data integrity and conservative fallback;
it is not a claim that QEMU emulates HDD/SSD latency accurately
or that physical throughput or complete boot time improved.

The same exact candidate ISO also passed existing NVMe read/unaligned
integrity tests at CAP.MQES=2047/15/1 (64/16/2 entries; 63/15/1
outstanding); both 4 MiB passes per case exited zero. Both native
kernels linked, the ISO's embedded kernel bytes matched the builds,
and the full verify-native suite passed.
