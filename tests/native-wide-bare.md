# Native kernel byte-copy and fill benchmark

This optional benchmark compares existing REP MOVSB/STOSB with the
wide REP MOVSQ/STOSQ implementations in native_bytes.h on the actual
virtual CPU, not inside the BasicOS ELF interpreter.

Build on an x86-64 Linux toolchain from the repo root:

    mkdir -p build/wide-bench/boot/grub
    gcc -m64 -mno-red-zone -c src/boot.S -o build/wide-bench/boot.o
    gcc -O2 -std=gnu11 -ffreestanding -fno-pie -fno-pic -fno-stack-protector -fno-asynchronous-unwind-tables -mno-sse -mno-mmx -msoft-float -m64 -mno-red-zone -Isrc -Wall -Wextra -Werror -c tests/native-wide-bare.c -o build/wide-bench/bench.o
    ld -z noexecstack -m elf_x86_64 -T src/kernel.ld build/wide-bench/boot.o build/wide-bench/bench.o -o build/wide-bench/boot/bench.elf
    printf 'set timeout=0\nserial --unit=0 --speed=115200\nterminal_output serial\nmenuentry "Native byte benchmark" {\n multiboot2 /boot/bench.elf\n boot\n}\n' > build/wide-bench/boot/grub/grub.cfg
    grub-mkrescue -o build/native-wide-bench.iso build/wide-bench
    qemu-system-x86_64 -machine pc,accel=tcg -cpu max -m 256 -display none -serial stdio -monitor none -nic none -device isa-debug-exit,iobase=0xf4,iosize=0x04 -cdrom build/native-wide-bench.iso

Expect four COPY and FILL pairs in hexadecimal TSC ticks, alternating
which path runs first, followed by NATIVE_WIDE_BENCH_OK and QEMU exit
status 33. The benchmark checks output and guard bytes. Divide old by
wide to compare the raw primitives, not end-to-end desktop startup.
The actual kernel performs a short bounded boot calibration and only
switches each primitive when the wide path takes over 25% fewer ticks.
