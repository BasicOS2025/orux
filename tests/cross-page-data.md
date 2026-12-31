# Unaligned scalar/SIMD data operations across high virtual mappings

The interpreter already implemented LDDQU, scalar F2 data operations and the operand-size-prefixed immediate MOV, but these paths required a single physically contiguous backing. Ordinary loads/stores can straddle adjacent virtual pages separately allocated by `mprotect`, even when both mappings have the necessary permissions. The prior result was a false interpreter fault unrelated to opcode availability or exhausted spill capacity.

Use the existing checked `elf_user_copy_from` / `elf_user_copy_to` routines for these operations. Their contiguous fast path is retained; the fragmented path validates each piece with the original read/write permission checks. Loads stage bytes in a local buffer before updating the destination register. Stores preflight every fragment before copying; no permission or sandbox policies are relaxed. Preserve the register and INC/DEC behavior of the `66 C7/FF` group. No changes to executable access, memory allocation limits, or syscall security.

## Disposable guest regression

Build the ordinary data-only PIE fixture variants with the guest's actual ELF loader:

```sh
for n in $(seq 0 13); do
  gcc -nostdlib -fPIE -pie -Wl,--dynamic-linker=/lib64/ld-linux-x86-64.so.2 \
      -DCROSS_CASE="$n" tools/cross-page-data-probe.S -o "cross-page-data-$n.elf"
done
```

Install as `/apps/cross-page-data-N.elf` in a disposable system disk with matching loader/libc. Boot a fresh QEMU q35 snapshot per case (TCG, 2 vCPUs, 2048 MiB, network off), run `run /apps/cross-page-data-N.elf` and check the serial log. The probe reserves an ordinary private anonymous high region, separately commits two adjacent 4 KiB data pages and initializes exact known bytes. No executable mappings are created.

| Cases | Operation / protection | Exact V202 result | Candidate result |
| --- | --- | --- | --- |
| 0 | unaligned 16-byte LDDQU read | interpreter fault | exact 16-byte result, exit 0 |
| 1 | unaligned MOVSD read | interpreter fault | exact 8-byte result, exit 0 |
| 2 | unaligned MOVSD write | interpreter fault | exact 8-byte result and guards, exit 0 |
| 3 | unaligned immediate 16-bit MOV write | interpreter fault | exact 2-byte result and guards, exit 0 |
| 4–5 | read across inaccessible second page | not retested | interpreter fault, no success marker |
| 6–7 | write across read-only second page | not retested | interpreter fault, no success marker |
| 8–11 | original operations within one page | not retested | all exact, exit 0 |
| 12–13 | valid reads across read-only second page | not retested | both exact, exit 0 |

These are real virtual-machine instruction and permission regressions. The candidate was built on V202 (`cba076d10e7923a612f05340de616b4f40df39a6`), both native kernels linked, the embedded ISO kernels matched exactly, and `verify-native` including seccomp BPF and user namespace checks passed. The tests do not establish physical GPU acceleration or successful Chrome/YouTube playback; the real browser must still be tested separately.
