# Integrated storage driver and NTFS verification

The three controller changes and the NTFS cache were integrated in one
kernel, then individually exercised on fresh disposable QEMU disk
fixtures. Both freestanding kernel architectures linked and the full
`make verify-native` suite passed (including IDE PRD, AHCI queue,
NVMe queue and NTFS fixture regressions).

| Integrated test | Verified observations |
|---|---|
| PATA i440fx/PIIX | DMA ready/read/write, 256-sector request, 8 MiB byte digest `8d5540d32dc5d325`, 88 ms, unaligned reads, directory creation and cold reboot persistence, exit 0 |
| SATA q35 AHCI | NCQ depth 8, multi-entry PRDT, 4096-sector bulk, two 32 MiB passes (116/91 ms), digest `b3b751ded7bb6325`, exit 0 |
| NVMe q35 | 64-entry queue, 63 pending commands, 504-sector batch, two 4 MiB passes (34/8 ms), unaligned integrity, exit 0 |
| NTFS on q35 AHCI | test-only kernel shell fixture, same exact 4 MiB hash `0598617bd7e22325` for raw 37/32/29 ms and file 35/29/30 ms; controller commands raw 18 each, NTFS cold 20 then 18/18, fragmented/sparse checks passed |

See individual driver documents for paired baseline timings, capability
and fallback tests. Measurements are QEMU/TCG workloads, not physical
disk guarantees or a demonstrated LXQt boot time. The NTFS fixture is
separate from the exFAT system volume. No host physical disk was
connected to the guest. The NTFS benchmark hook is test-only.
