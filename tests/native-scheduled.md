# Scheduled real Debian dynamic ELF fixture

This **standalone test kernel** combines the native dynamic ELF loader and
the timer preemption proof. It loads two instances of the real Debian
coreutils echo PIE, the actual Debian dynamic linker and glibc, using
the exact three signed package fixtures listed in [native-dynamic.md](native-dynamic.md).
Each instance has its own page pool, CR3, TLS, GPR/SSE state, initial
stack, file-descriptor offsets, brk/mmap bookkeeping and stdout capture.
The file fixtures themselves are read-only.

A real PIT interrupt preempts user mode and alternates the two runnable
contexts; interrupts are masked during a bounded syscall. The kernel
checks the active CR3 on IRQ and syscall entry. Both instances must
actually write their own expected line and exit zero, receive timer
interrupts, and have distinct physical TLS backing. The signed
binaries are not modified or interpreted.

This is not production BasicOS scheduling, a general-purpose loader,
a real filesystem, arbitrary ELF, seccomp, signals, network, graphics,
Chrome, or a full Linux ABI. It only supports the fixed trusted fixture.
The supervisor handles only expected timer/syscall events and reports
unexpected faults. The same loader limits and security cautions as the
previous native-dynamic test apply.

## Reproduce

Follow [native-dynamic.md](native-dynamic.md), substituting
`tests/native-scheduled.c` and `tests/native-scheduled.S` for the
corresponding test sources. Use the same `tests/native-busybox-kernel.ld`
linker script and three verified signed modules in the same order. Use
one vCPU and 256 MiB guest RAM.

Expect `BASICOS_NATIVE_DYNAMIC_TASK_1_OK` and
`BASICOS_NATIVE_DYNAMIC_TASK_2_OK` from actual echo, two
`NATIVE_SCHEDULED_TASK_EXIT` markers with nonzero ticks and syscall
counts, `NATIVE_SCHEDULED_BOTH_REAL_DYNAMIC_ELFS_OK`, and QEMU exit 33.
Output and exit ordering may differ between runs.

Negative controls: in separate throwaway copies, omit the CR3 write
inside `switch_context`, or change an executable PT_LOAD in a copy of
the trusted echo module from RX to RWX. The first must report
`NATIVE_SCHEDULED_FAIL wrong process CR3` and the second
`NATIVE_SCHEDULED_FAIL ELF permissions/bounds`; both must exit 35
without the final success marker.
