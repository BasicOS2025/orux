/* SPDX-License-Identifier: GPL-2.0-only */
/* Same guest opcode workload for native ring3 and interpreted ELF.
 * Input/output: none -> RAX elapsed TSC ticks, R12D checksum. */
.macro ring3_loop
    rdtsc
    shl $32,%rdx
    or %rdx,%rax
    mov %rax,%r14
    mov $500000,%ecx
    mov $0x13579bdf,%r12d
1:
    rol $5,%r12d
    xor $0x9e3779b9,%r12d
    add %ecx,%r12d
    dec %ecx
    jnz 1b
    rdtsc
    shl $32,%rdx
    or %rdx,%rax
    sub %r14,%rax
.endm
