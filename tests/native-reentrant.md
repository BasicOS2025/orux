# Standalone native execution return and recovery proof

This builds on [native-dynamic.md](native-dynamic.md), using the same
trusted Debian coreutils echo, dynamic loader and libc fixture. The
test enters actual hardware ring 3, executes echo and returns to its
supervisor, then intentionally faults a fixed user instruction on a
supervisor-only address. The page-fault handler returns control to the
supervisor; a fresh dynamic echo run succeeds afterwards. Each run
gets a new logical user address space and reset fixture descriptors.
The original supervisor CR3 and FS base are restored and checked.

It is an isolated single-core test kernel, not a production task
scheduler or a general syscall/user-fault implementation. The test
GDT/IDT/TSS and syscall MSRs remain initialized within this standalone
kernel. It demonstrates bounded return/fault recovery as an integration
milestone; arbitrary ELF, preemption, real process scheduling and
production resource ownership are not implemented.

Reproduce using the build steps in native-dynamic.md, substituting
`tests/native-reentrant.c` and `tests/native-reentrant-entry.S`.
Keep the same test linker script, three signed fixture modules, and
QEMU exit port. Expect two actual BASICOS_NATIVE_DYNAMIC_OK output
lines, NATIVE_REENTRANT_ELF_EXIT_OK twice, the deliberate
NATIVE_REENTRANT_USER_FAULT_RECOVERED and
NATIVE_REENTRANT_KERNEL_CONTINUES_OK markers, followed by
NATIVE_REENTRANT_ALL_OK and exit status 33.
