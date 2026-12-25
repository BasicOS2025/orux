# BasicOS native user-mode diagnostic

From the idle 64-bit recovery shell, run `nativeprobe`. It executes a
fixed built-in instruction sequence in real hardware ring 3, using
separate user page tables at a reserved high virtual address (not a
kernel identity alias). The existing kernel mappings remain
supervisor-only. No arbitrary application is accepted by this command.

The probe verifies a bounded syscall, hardware denial of supervisor
read, RX write, NX execution and port I/O, then returns to the original
kernel context and repeats the valid syscall. It restores the original
CR3, FS base, syscall MSRs and IDT; the extended GDT retains the same
kernel selectors and the diagnostic TSS. On 32-bit builds it reports
unsupported. It does not run when a live Wayland application is
active, interrupts are enabled, the CPU lacks NX/SYSCALL, or the
expected boot task-register configuration is unavailable.

Expected serial output:

    NATIVE_USER_PROBE_SYSCALL_OK
    NATIVE_USER_PROBE_SUPERVISOR_DENIED
    NATIVE_USER_PROBE_RX_WRITE_DENIED
    NATIVE_USER_PROBE_NX_EXEC_DENIED
    NATIVE_USER_PROBE_IO_DENIED
    NATIVE_USER_PROBE_SYSCALL_OK
    NATIVE_USER_PROBE_KERNEL_RETURN_OK
    NATIVE_PROBE_OK

Reproduce by booting the x86-64 kernel in a throwaway QEMU image in
native recovery mode; run nativeprobe twice, `ramzip test`,
`run native-abi.elf` (include the existing native ABI probe module),
then nativeprobe and native-abi again. The normal interpreter and
native Wayland/RAMZIP ABI must remain functional.

This is a diagnostic integration milestone only. Normal Linux ELF,
Chrome, Electron, and other applications continue through the
existing interpreter. There is no production native ELF loader,
scheduler, syscall dispatcher, or user-fault framework for arbitrary
applications yet.
