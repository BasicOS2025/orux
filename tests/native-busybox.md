# Standalone native Debian BusyBox echo experiment

This is an **isolated test kernel**, not the production BasicOS ELF
execution path. It directly loads a trusted static Debian BusyBox ELF
and runs the fixed command `busybox echo BASICOS_NATIVE_BUSYBOX_OK` in
hardware-protected x86-64 ring 3. It provides a constrained Linux-style
initial stack/auxv, a small page-table-backed user address space, W^X,
bounded console I/O, basic heap/anonymous memory, thread-local FS,
RDRAND entropy, and a small syscall subset. It starts as an unprivileged
UID/GID 1000; attempts to transition to any other credential fail.

The verified fixture is Debian trixie amd64 busybox-static
1:1.37.0-6+b9, extracted from a package downloaded using the signed APT
repository. Its executable SHA-256 is
7ae95c260622412ceba6eb9f45d68f616cdc091a1d71d6c0a08b5875bb2c31dd.
Only use a known trusted fixture. This test has no production process
manager, dynamic ELF loader, arbitrary filesystem I/O, scheduler,
comprehensive Linux syscall support, driver support, or Chrome.
It does not implement complete POSIX mmap/brk/mprotect/fd semantics.
It must not be used to execute arbitrary untrusted applications.

## Reproduce

Use the official signed Debian package from a trusted APT configuration,
extract it with dpkg-deb, and use its static usr/bin/busybox file.
Do not install the package into the host merely for testing.

    mkdir -p build/native-busybox/boot/grub
    gcc -m64 -mno-red-zone -c src/boot.S -o build/native-busybox/boot.o
    gcc -m64 -mno-red-zone -c tests/native-busybox-entry.S -o build/native-busybox/entry.o
    gcc -O2 -std=gnu11 -ffreestanding -fno-pie -fno-pic -fno-stack-protector -fno-asynchronous-unwind-tables -mno-sse -mno-mmx -msoft-float -m64 -mno-red-zone -Wall -Wextra -Werror -c tests/native-busybox.c -o build/native-busybox/fixture.o
    ld -z noexecstack -m elf_x86_64 -T tests/native-busybox-kernel.ld build/native-busybox/boot.o build/native-busybox/entry.o build/native-busybox/fixture.o -o build/native-busybox/boot/fixture.elf
    cp /path/to/extracted/usr/bin/busybox build/native-busybox/boot/busybox
    printf 'set timeout=0\nserial --unit=0 --speed=115200\nterminal_output serial\nmenuentry "Native BusyBox fixture" {\n multiboot2 /boot/fixture.elf\n module2 /boot/busybox busybox\n boot\n}\n' > build/native-busybox/boot/grub/grub.cfg
    grub-mkrescue -o build/native-busybox.iso build/native-busybox
    qemu-system-x86_64 -machine pc,accel=tcg -cpu max -m 256 -display none -serial stdio -monitor none -nic none -device isa-debug-exit,iobase=0xf4,iosize=0x04 -cdrom build/native-busybox.iso

Expect NATIVE_BUSYBOX_ELF_LOAD_OK, NATIVE_BUSYBOX_RING3_ENTER,
BASICOS_NATIVE_BUSYBOX_OK (actual BusyBox output), and
NATIVE_BUSYBOX_RING3_OK with QEMU exit status 33.

The test loader rejects W+X load segments, out-of-bounds file sizes,
dynamic ELF, and unsupported virtual addresses. In a throwaway ISO,
modify only a copy of the trusted fixture's ELF program headers: set
one executable segment's flags to RWX or its file size to an enormous
out-of-bounds value. Both must fail before user execution with
NATIVE_BUSYBOX_FAIL ELF permissions/bounds and QEMU exit status 35.
