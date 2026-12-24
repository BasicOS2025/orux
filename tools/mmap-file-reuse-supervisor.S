/* SPDX-License-Identifier: GPL-2.0-only */
.section .text
.global _start
_start:
    mov $56,%eax
    mov $17,%edi
    xor %esi,%esi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    js fail
    jnz parent
    lea path(%rip),%rdi
    lea args(%rip),%rsi
    mov %rdi,(%rsi)
    movq $0,8(%rsi)
    xor %edx,%edx
    mov $59,%eax
    syscall
    jmp fail
parent:
    mov %rax,%r12
    mov $61,%eax
    mov %r12,%rdi
    lea status(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    cmp %r12,%rax
    jne fail
    cmpl $0,status(%rip)
    jne fail
    xor %edi,%edi
    jmp exit
fail:
    mov $1,%edi
exit:
    mov $231,%eax
    syscall
.section .rodata
path:.asciz "/apps/mmap-file-reuse-probe.elf"
.section .bss
.align 8
args:.space 16
status:.space 4
