# Opt-in real BasicOS kernel native ELF diagnostic

`nativeelfprobe` is a deliberately limited diagnostic in the real x86-64
BasicOS recovery shell. It runs only the exact three previously verified
Debian binaries listed in [native-dynamic.md](native-dynamic.md), as
optional boot modules named `native-echo`, `native-ld-linux`, `native-libc`.
All sizes and SHA-256 fingerprints are checked before native execution.
They are not included in the default ISO. With no explicit native test
modules, the diagnostic instead reads the exact installed Debian files
from the system volume: /usr/bin/echo, /lib64/ld-linux-x86-64.so.2,
and /lib/x86_64-linux-gnu/libc.so.6 (with usr-merged alternatives).
A partial or invalid explicit boot set fails without falling back to disk.
Disk copies are bounded, hashed and released even when verification fails.

The actual Debian coreutils echo PIE and dynamic loader run at private
high virtual addresses, preserving the original supervisor identity
map. The diagnostic maps only its own temporary physical pages, rejects
W+X, checks user pointers in the bounded, read-only fixture syscall ABI,
and limits syscall count. It allocates 12 MiB temporarily, scrubs
committed pages and releases the extent after the supervisor CR3, FS,
IDT, syscall MSRs and x87/SSE state are restored. The prior fixed
`nativeprobe` tests still use the same entry path.

This is **not** a general native app launcher, a native production
scheduler, a filesystem, an arbitrary ELF execution interface, Chrome,
Wine or a full Linux ABI. It requires the idle recovery shell and
the exact trusted fixtures. It borrows an idle, already-enabled xAPIC timer as a five-second
user-mode watchdog, refusing the fixture if the watchdog is unavailable.
This is not general asynchronous process scheduling. Never add arbitrary binaries or use this
diagnostic as the default application execution path.

## Reproduce

Build `make kernels verify-native`. In a separate recovery ISO using
the real `build/boot/orux64.elf`, add the verified fixture files to the
GRUB module list:

    module2 /boot/echo native-echo
    module2 /boot/ld-linux native-ld-linux
    module2 /boot/libc native-libc

Use the fixed checksums in native-dynamic.md and include native-abi.elf
as an additional test module. Boot with `desktop=native` (idle recovery
shell, not LXQt autostart), 1536 MiB RAM, single x86-64 guest CPU. Run:

    nativeprobe watchdog
    nativeprobe
    nativeelfprobe
    nativeelfprobe
    nativeelfprobe
    ramzip test
    run native-abi.elf
    nativeprobe
    nativeelfprobe

Each ELF probe must print the real echo output
`BASICOS_NATIVE_DYNAMIC_OK`, `NATIVE_FIXTURE_TEMP_ALLOC_KIB 12288`,
`NATIVE_FIXTURE_TEMP_RELEASE_KIB 12288`, and
`NATIVE_REAL_KERNEL_DYNAMIC_ELF_OK`. The fixed tests must continue to
deny supervisor access, RX write, NX execution and I/O, and native ABI
and RAMZIP tests must pass.

With one missing or modified explicit boot fixture, the diagnostic must report
`NATIVE_ELF_PROBE_FAIL` before reserving native ELF pages, and the fixed native probe
and RAMZIP must still work. In an i386 recovery ISO the command reports
that x86-64 is required, and RAMZIP continues to work.

The real kernel watchdog test executes a fixed infinite user loop and
expects an actual timeout. It also lets the timer expire during an
interrupt-masked, fixed diagnostic syscall to test draining the pending
IRQ before restoring the original APIC timer, local interrupt masks
and PIC masks. Expect `NATIVE_USER_WATCHDOG_TIMEOUT_OK`,
`NATIVE_USER_WATCHDOG_PENDING_IRQ_OK`,
`NATIVE_USER_WATCHDOG_RESTORE_OK` and `NATIVE_WATCHDOG_PROBE_OK`.
Run the original probe and real ELF diagnostic again afterwards. A
QEMU `-cpu max,-apic` guest must fail closed for the watchdog and ELF
diagnostic, return its temporary memory, and still pass the original
non-interrupting native probe and RAMZIP test.

## Installed package path

In a separate disposable exFAT guest disk with the exact signed libc6
runtime files already installed, use the signed Debian coreutils 9.7-3
package (catalog SHA256
1299ab6f9389a288eb2f5f3dd222c26cc777b9a2d5ecb6ee4cbd340cebcdada2).
Do not supply the three explicit native boot fixtures. Verify
`nativeelfprobe` fails before coreutils installation. Install the known
package using `sudo dpkg -i coreutils.deb` and require the real package
installer to save it to disk. Run `nativeelfprobe` again, then reboot
the same isolated disk and repeat without reinstalling. Expect
`NATIVE_FIXTURE_VERIFIED_INSTALLED_DEBIAN_FILES`,
`BASICOS_NATIVE_DYNAMIC_OK`, `NATIVE_FIXTURE_DISK_BYTES_RELEASED`
and `NATIVE_REAL_KERNEL_DYNAMIC_ELF_OK` both times.

On a separate copied disk, tamper with the same-sized installed echo
file. Expect failure before reserving the native ELF arena, release of
the disk staging bytes, and working watchdog/RAMZIP afterwards. A bad
explicit boot module must also fail even if the valid installed files
exist on that disposable disk. This test proves a known installed
dynamic ELF executes natively; it does not enable arbitrary packages.

## Real-kernel parallel fixture

`nativeelfprobe parallel` runs two instances of the same known real
Debian executable concurrently under the actual BasicOS recovery
kernel. Each has a distinct CR3, private stack, TLS, file-descriptor
state, GPR/SSE state and a distinct expected output line. A borrowed
idle xAPIC one-shot timer is rearmed at approximately 1 ms intervals
for up to 5000 ticks. The kernel saves/restores the actual user context
at each interrupt, checks CR3/FS before returning to user mode, and
switches to the surviving task when the other exits. The task pair
reserves two 6 MiB pools (12 MiB total) and releases both; actual
committed fixture pages were about 4.23 MiB per process. Disk staging
is also released.

In both the explicit-fixture recovery ISO and the installed-file
test disk, repeat `nativeelfprobe parallel` three times between
normal `nativeelfprobe`, `nativeprobe watchdog` and `ramzip test`.
Expect distinct actual echo lines
`BASICOS_NATIVE_DYNAMIC_TASK_1_OK` and
`BASICOS_NATIVE_DYNAMIC_TASK_2_OK`, nonzero ticks for each,
two allocations/releases of 6144 KiB, and
`NATIVE_REAL_KERNEL_DYNAMIC_PAIR_OK`. The supervisor must remain
usable after each run.

A separate negative-test kernel that omits the CR3 write in
`pair_switch` must reject the wrong context before user execution,
release both pools, and still pass the single ELF/fixed/RAMZIP
diagnostics. This also exercises restoration of the known kernel SS,
DS and ES selectors after an interrupt abort. With no xAPIC or
insufficient temporary RAM (tested in a 512 MiB guest), the pair
must refuse safely and leave the recovery shell functioning.

The parallel mode is limited to the exact signed diagnostic fixture.
It is not the production application scheduler, arbitrary ELF,
signals, process isolation policy or general syscall integration.

## Real-kernel read-only coreutils fixture

`nativeelfprobe tools` runs the exact digest-pinned Debian `wc` and
`od` installed by the coreutils package, using the same verified glibc
and ELF interpreter as the echo fixture. Each process has an independent
6 MiB temporary arena and a bounded 512 KiB user stack; the only extra
readable file is the verified installed `/usr/bin/echo`. The fixed argv
is `wc -c /usr/bin/echo` and `od -An -tx1 -N4 /usr/bin/echo`. Expected
stdout is `43432 /usr/bin/echo` and ` 7f 45 4c 46`, respectively.
Tests repeat the pair three times, verify both success and temporary RAM
release, then exercise echo, parallel echo, Rust, watchdog and RAMZIP.
On a disposable copy with a same-sized corrupted input/executable, the
probe must fail verification and release staging memory. This diagnostic
is not yet arbitrary native command execution or general Linux VFS access.
