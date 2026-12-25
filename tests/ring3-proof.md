# Standalone native x86-64 user-mode proof

This is **not a production BasicOS execution path**. It is a standalone
Multiboot test kernel and a fixed, built-in user instruction sequence.
It demonstrates a future possibility for faster ELF execution while
retaining hardware privilege separation. Current BasicOS still runs
Linux ELF through the permission-aware interpreter.

The proof uses two distinct CR3 roots, each with three explicit user PTEs: shared
read/execute code, private read/write NX stack and private read/write NX
data at identical virtual addresses. The kernel's identity mappings
remain supervisor-only. The test installs a dedicated GDT/TSS, page
fault handler and single-core SYSCALL entry. It validates its fixed
syscall buffer range and demonstrates:

* actual ring-3 SYSCALL with a bounded user buffer;
* rejection of a syscall pointer to supervisor-only memory and one
  that crosses the end of the user data page;
* hardware page faults on user reads/writes to supervisor memory, on
  user writes to RX code, on execution from an NX data page, and on
  direct access to the other context's supervisor-only physical alias;
* two sequential ring-3 contexts with independent CR3 roots, distinct
  private data at exactly the same VA, and no cross-context data writes;
* identical deterministic checksum 8702b3ce from a 500,000-iteration
  integer loop in ring 3 and in the existing BasicOS ELF interpreter.

It does **not** implement arbitrary ELF execution, a full process
manager, interprocess permissions, a production syscall ABI,
interrupts, signal handling, scheduler, seccomp, namespace policy,
fault containment for arbitrary programs, or Chrome. Do not use this
test kernel to run arbitrary binaries. Do not expose the test syscall
entry as a production service.

## Reproduce

From the repo root on x86-64 Linux with GCC, binutils, GRUB and QEMU:

    mkdir -p build/ring3-proof/boot/grub
    gcc -m64 -mno-red-zone -c src/boot.S -o build/ring3-proof/boot.o
    gcc -m64 -mno-red-zone -c tests/ring3-proof-asm.S -o build/ring3-proof/asm.o
    gcc -O2 -std=gnu11 -ffreestanding -fno-pie -fno-pic -fno-stack-protector -fno-asynchronous-unwind-tables -mno-sse -mno-mmx -msoft-float -m64 -mno-red-zone -Wall -Wextra -Werror -c tests/ring3-proof.c -o build/ring3-proof/proof.o
    ld -z noexecstack -m elf_x86_64 -T src/kernel.ld build/ring3-proof/boot.o build/ring3-proof/proof.o build/ring3-proof/asm.o -o build/ring3-proof/boot/proof.elf
    printf 'set timeout=0\nserial --unit=0 --speed=115200\nterminal_output serial\nmenuentry "Native ring3 proof" {\n multiboot2 /boot/proof.elf\n boot\n}\n' > build/ring3-proof/boot/grub/grub.cfg
    grub-mkrescue -o build/ring3-proof.iso build/ring3-proof
    qemu-system-x86_64 -machine pc,accel=tcg -cpu max -m 256 -display none -serial stdio -monitor none -nic none -device isa-debug-exit,iobase=0xf4,iosize=0x04 -cdrom build/ring3-proof.iso

Expect NATIVE_RING3_TWO_ADDRESS_SPACES_OK, both private-VA markers,
all five fault-denial markers for each context, and
QEMU exit status 33. Native and interpreted loops share
ring3-loop.inc, so the arithmetic instruction sequence is identical.

    gcc -nostdlib -static -no-pie tests/ring3-loop-interpret.S -o ring3-loop-interpret.elf

Add that ELF to an isolated BasicOS test disk or GRUB module and run
it under the normal interpreter. Expect NATIVE_INTERPRETED_LOOP_TICKS,
the same 8702b3ce checksum, and exit code 0. Compare TSC tick counts only
on the same guest CPU configuration, alternating runs. This measures a
tiny CPU-only instruction loop, **not** application, browser, or boot
speed.
