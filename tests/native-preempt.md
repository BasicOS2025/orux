# Standalone hardware timer and native context-switch proof

This is a **test-only** x86-64 Multiboot kernel. It uses a legacy PIT/PIC
timer to preempt two fixed non-yielding ring-3 loops at approximately
1 kHz. Each loop uses identical virtual addresses with a distinct CR3
root, private stack and data pages, and a different FS base. The IRQ
entry saves all 15 GPRs plus the hardware return frame, and the scheduler
saves/restores FXSAVE64 state and FS base. Each loop continuously checks
its GPR, stack, XMM0 and TLS canaries and increments its own counter.

Each loop also executes actual Linux-numbered getpid and write syscalls.
The fixed syscall dispatcher masks interrupts, checks its user buffer and
returns the correct task identity. Each task must reject a supervisor
pointer with EFAULT exactly once.

After 40 real timer interrupts the supervisor requires exactly 20 for
each context, nonzero independent counters and no canary failures. It
checks the saved GPR/SSE/TLS/stack values, masks the timer and restores
the original supervisor CR3 and FS base before exiting QEMU.

With the optional fault-test build, task 2 deliberately reads a
supervisor-only address after its fourth interrupt. The page-fault handler
terminates only that task, switches to task 1, and requires 36 timer
interrupts for the healthy task and four for the terminated one.

This is not the production BasicOS scheduler, arbitrary ELF execution,
multicore support, a general syscall scheduler or full extended-state management.
Only the fixed built-in loops execute. The proof handles only its expected
timer IRQ, two bounded syscalls and the optional fixed page fault and is not suitable for running untrusted binaries. Production
must also initialize/scrub all user architectural state, implement general
exception handling, preemption-safe syscall paths, resource ownership,
scheduler locks, and validated mappings.

## Reproduce

Use the build and QEMU steps in [ring3-proof.md](ring3-proof.md),
substituting `tests/native-preempt.c` and `tests/native-preempt.S` for
the corresponding test files. Use one vCPU, `-cpu max`, the same 256 MiB
guest and ISA debug exit port. Expect two `NATIVE_PREEMPT_TASK` lines with
20 ticks each (hexadecimal 14), nonzero counters, followed by
`NATIVE_PREEMPT_GPR_TLS_SSE_STACK_OK`,
`NATIVE_PREEMPT_PRIVATE_CR3_OK`, `NATIVE_PREEMPT_SYSCALL_ISOLATION_OK`,
`NATIVE_PREEMPT_ALL_OK`, and QEMU
exit status 33.

Negative controls: compile separate throwaway copies that omit one of
`switch_user_pages(current)`, `wrmsr(0xc0000100,next->fs)` or
`fxrestore(next)` from the timer handler. Each must fail its canary
check and exit 35, with no final success marker. Never use these mutated
copies outside the standalone test.

For the fault-isolation variant, add `-DNATIVE_PREEMPT_FAULT_TEST=1`
to the C compilation of `tests/native-preempt.c`. Expect both syscall
success lines, `NATIVE_PREEMPT_FAULTY_TASK_TERMINATED` exactly once, 36
ticks for task 1 (hexadecimal 24) and four for task 2, followed by
`NATIVE_PREEMPT_HEALTHY_TASK_CONTINUED_OK` and exit 33.

Additional negative controls, each in a separate test copy: return
1001 for both getpid calls, return 0 instead of EFAULT for an invalid
buffer (do not dereference the invalid pointer), or omit the dead flag
assignment in the fault-test build. Each must exit 35 without the
final success marker.
