# PCI IDE Bus Master DMA

The independent kernel uses standard primary compatibility-mode PCI IDE
Bus Master DMA with a firmware-selected Multiword/Ultra DMA mode. A drive
that reports no supported active DMA mode, an invalid bus-master BAR,
or a native-mode taskfile is left on existing PIO. No chipset timing
registers are programmed; physical controllers need their own tests.

The synchronous ATA28 block API still supports 1–256 sectors. A
128 KiB kernel bounce buffer is 64 KiB-aligned and the PRDT uses at most
two 32-bit DMA descriptors. A zero PRD length encodes 64 KiB; no
descriptor or table crosses its 64 KiB boundary. Writes retain the
existing single-sector durability/flush semantics and are never retried
after ambiguous DMA completion. A failed DMA read can fall back to PIO
after stopping the DMA engine and successfully resetting the ATA
taskfile. If either step fails, the disk is quarantined.

Host boundary/capability unit tests:

```sh
gcc -std=c11 -Wall -Wextra -Werror -O2 tests/ide-bm-prd.c -o /tmp/ide-bm-prd
/tmp/ide-bm-prd
make kernels
```

For a real-emulator test, compile the supplied Linux-ABI guest probe
with `gcc -O2 -Wall -Wextra -Werror -fno-tree-vectorize` and place it at
`/apps/ide-dma.elf` on a disposable BasicOS system image. Generate
`/usr/share/basicos-ide-bulk-test.bin` containing 1,048,576 little-endian
64-bit words, each word computed as
`(index * 0x9e3779b97f4a7c15 + 0x68c27a11ab6de503) mod 2^64`.
Run the ISO on a true PATA (i440fx/PIIX) guest, not the q35 SATA guest:

```sh
qemu-system-x86_64 -machine pc -accel tcg -m 1536 -smp 2 -nic none \
  -display none -serial stdio -monitor none -no-reboot -boot d \
  -cdrom BasicOS.iso -drive if=none,id=sys,format=raw,file=disposable.img \
  -device ide-hd,drive=sys,bus=ide.0,unit=0
```

Run `run /apps/ide-dma.elf create` in the guest shell. A successful
probe checks every byte of the file, including an unaligned boundary
read, reports digest `8d5540d32dc5d325`, and creates a directory on
the test disk. Power off and boot the same image without snapshot
mode, then run `run /apps/ide-dma.elf persist` to confirm the directory
persisted. The DMA candidate should report
`IDE_BUS_MASTER_DMA_READY`, `IDE_BUS_MASTER_DMA_READ_OK`,
`IDE_BUS_MASTER_DMA_MAX_READ_OK sectors=256` and
`IDE_BUS_MASTER_DMA_WRITE_OK`, with no reset-fallback or unsafe-stop
messages. A baseline using the original PIO kernel should produce the
same digest and persistence result. Do not use a host/raw physical disk
for this test. Read timings are emulator/workload-specific.
