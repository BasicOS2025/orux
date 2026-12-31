# Native CPU RNG fallback

BasicOS is an independent kernel. The previous implementation already used
CPUID-gated 32-bit RDRAND and preferred a real VirtIO RNG. There is no boot
entropy pool or credited timer fallback. This change retains the existing
VirtIO device priority and blocking wait, accelerates the x86-64 CPU fallback
by using native 64-bit words, and adds a bounded CPUID-gated RDSEED fallback.
If every source fails, the request fails and output is scrubbed;
Linux getrandom continues returning EAGAIN. No timer or predictable PRNG
is substituted. No browser or syscall security policy is changed.

RDSEED is checked through CPUID leaf 7 subleaf 0 EBX bit 18. RDRAND
continues using leaf 1 ECX bit 30. Each instruction is attempted at most
64 times for each output word. CF must indicate success. On 32-bit builds
an RDSEED zero is retried even when CF=1, following AMD-SB-7055; x86-64
uses the unaffected 64-bit instruction. Vendor/model filtering is not used
because a VM can conceal the underlying family. The hardware-conditioner
source is not treated as equivalent to a non-validated timer source.

Primary references:
* Intel DRNG Software Implementation Guide:
  https://www.intel.com/content/www/us/en/developer/articles/guide/intel-digital-random-number-generator-drng-software-implementation-guide.html
* AMD-SB-7055:
  https://www.amd.com/en/resources/product-security/bulletin/AMD-SB-7055.html

## Verification

`make verify-native` includes `tests/rng-cpu.c`: injected unsupported
features, complete requests including non-word-aligned lengths, RDRAND
failure and bounded RDSEED fallback, both sources failing after a partially
written buffer (all output scrubbed), and VirtIO priority/short reads.
Actual host CPUID RDRAND also generates 100 pairs of 256-byte buffers
without exposing the random bytes. This is a functional test, not a proof
of statistical entropy quality.

`tests/rng-cpu-bench.c` compares the previous 32-bit instruction path to
the native-width path on the same CPU. Run:

    gcc -O2 -std=gnu11 -Wall -Wextra -Werror tests/rng-cpu-bench.c -o rngbench
    ./rngbench

A cloud x86-64 AMD EPYC 9V74 run of 10,000 requests of 256 bytes had
five old/new pairs. Medians were 34.244 ms and 25.090 ms respectively
(~26.7% lower acquisition time), not a whole-boot measurement.

Native i386 32-bit RDSEED/erratum test kernel (not a production kernel):

    gcc -m32 -march=i386 -ffreestanding -fno-pie -fno-pic -fno-stack-protector -mno-sse -mno-mmx -msoft-float -O2 -Wall -Wextra -Werror -c tests/rng-cpu-32.c -o rng-cpu-32.o
    gcc -m32 -c src/boot.S -o rng-boot32.o
    ld -z noexecstack -m elf_i386 -T src/kernel.ld rng-boot32.o rng-cpu-32.o -o rng-cpu-32.elf

Use a throwaway GRUB Multiboot2 ISO and run QEMU with
`-cpu max,-rdrand,+rdseed -device isa-debug-exit,iobase=0xf4,iosize=0x04`.
Expect RNG_CPU_32_RDSEED_OK, RNG_CPU_32_ERRATUM_OK and QEMU exit status 33.
This verifies the exact compiled helper's 32-bit zero-rejection, retries
and scrubbing plus a real 32-bit RDSEED instruction. It is not a full
32-bit guest boot or a Statistical Randomness test.

For the production BasicOS kernel on a disposable system disk install
`tools/rng-hardware-probe.S` and `tools/rng-unavailable-probe.S` compiled with
`gcc -nostdlib -static -no-pie` in /apps. Use QEMU with no network and
test each source independently:

| CPU/device configuration | Guest command | Expected |
|---|---|---|
| `-cpu max,+rdrand,-rdseed` | run /apps/rng-hardware.elf | RNG_HARDWARE_OK, exit 0 |
| `-cpu max,-rdrand,+rdseed` | run /apps/rng-hardware.elf | RNG_HARDWARE_OK, exit 0 |
| `-cpu max,-rdrand,-rdseed -device virtio-rng-pci,disable-modern=on` | run /apps/rng-hardware.elf | RNG_HARDWARE_OK, exit 0 |
| `-cpu max,-rdrand,-rdseed` | run /apps/rng-unavailable.elf | RNG_UNAVAILABLE_EAGAIN_OK, exit 0 |

QEMU 10.0.13 TCG, q35, two CPUs, 1536 MiB, the same throwaway
SATA system image and both exact V197 baseline and candidate kernels:
all four candidate source profiles passed. In V197 RDSEED-only, the
unavailable probe instead reports EAGAIN, as expected. VirtIO-only and no
source retained their old behavior. Three paired RDRAND-only trials
measured median shell-command-to-probe-marker 195 vs 162 ms, with
individual trials varying substantially. Minimal shell boot had a median
of 1.040 vs 1.012 seconds (wall clock). These data are not evidence of
a material whole-system boot speedup, real old-PC performance or LXQt setup
speed. No desktop or Chrome playback claim is made.

## Old machines with no trusted hardware source (separate work)

A native trusted software entropy source still needs a port of the vetted
Jitterentropy library, not an unaudited timer loop or an entropy counter
assigned arbitrary credit. The upstream freestanding implementation
(https://github.com/smuellerDD/jitterentropy-library, inspected commit
4e8fe9964d8e97967145d2b833efe420dd275e9e) supports a bare-metal configuration
but requires six C runtime functions (memcpy, memset, malloc, free, strlen,
snprintf), lock-free 32-bit atomics and a usable high-resolution timer. Its
timed sources must be compiled with -O0 and health tests remain mandatory.
The BasicOS i386/old-CPU path must check timer/atomic support before use,
provide a bounded zeroizing allocator and serialize collector access.
Test both startup and continuous health failure, timer absence or poor
resolution, restart entropy validation, real old processors and VM timer
behavior before crediting the source. Do not assume passing host/EFI
tests proves acceptable entropy on this kernel or every VM. Existing
VirtIO RNG is the trusted fallback for VMs without hardware instructions.
