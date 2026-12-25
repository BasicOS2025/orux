# Standalone hardware timer and native context-switch proof

This is a **test-only** x86-64 Multiboot kernel. It uses a legacy PIT/PIC
timer to preempt two fixed non-yielding ring-3 loops at approximately
1 kHz. Each loop uses identical virtual addresses with a distinct CR3
root, private stack and data pages, and a different FS base. The IRQ
entry saves all 15 GPRs plus the hardware return frame, and the scheduler
saves/restores FXSAVE64 state and FS base. Each loop continuously checks
its GPR, stack, XMM0 and TLS canaries and increments its own counter.

After 40 real timer interrupts the supervisor requires exactly 20 for
each context, nonzero independent counters and no canary failures. It
checks the saved GPR/SSE/TLS/stack values, masks the timer and restores
the original supervisor CR3 and FS base before exiting QEMU.

This is not the production BasicOS scheduler, arbitrary ELF execution,
multicore support, a syscall scheduler or full extended-state management.
Only the fixed built-in loops execute. The proof handles only its expected
timer IRQ and is not suitable for running untrusted binaries. Production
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
`NATIVE_PREEMPT_PRIVATE_CR3_OK`, `NATIVE_PREEMPT_ALL_OK`, and QEMU
exit status 33.

Negative controls: compile separate throwaway copies that omit one of
`switch_user_pages(current)`, `wrmsr(0xc0000100,next->fs)` or
`fxrestore(next)` from the timer handler. Each must fail its canary
check and exit 35, with no final success marker. Never use these mutated
copies outside the standalone test.
