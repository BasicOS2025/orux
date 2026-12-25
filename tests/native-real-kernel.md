# Opt-in real BasicOS kernel native ELF diagnostic

`nativeelfprobe` is a deliberately limited diagnostic in the real x86-64
BasicOS recovery shell. It runs only the exact three previously verified
Debian binaries listed in [native-dynamic.md](native-dynamic.md), as
boot modules named `native-echo`, `native-ld-linux`, `native-libc`.
All sizes and SHA-256 fingerprints are checked before allocation or
execution. They are not included in the default ISO.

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

With one missing or modified fixture, the diagnostic must report
`NATIVE_ELF_PROBE_FAIL` before allocation, and the fixed native probe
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
