/* SPDX-License-Identifier: GPL-2.0-only */
/* Scheduled ordinary mapping lifecycle. No protected memory access attempted
 * except valid mprotect transitions; verify resident state and neighboring data. */
.global _start
.text
_start:
    cmpq $2,(%rsp)
    jae child
    mov $57,%eax
    syscall
    test %rax,%rax
    js fail
    jnz parent
    lea self(%rip),%rdi
    lea args(%rip),%rsi
    mov %rdi,(%rsi)
    lea mode(%rip),%rax
    mov %rax,8(%rsi)
    movq $0,16(%rsi)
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
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    xor %edi,%edi
    jmp done
child:
    mov $9,%eax
    movabs $0x500000000,%rdi
    mov $4194304,%esi
    xor %edx,%edx
    mov $0x22,%r10d
    mov $-1,%r8
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r12
    mov $10,%eax
    mov %r12,%rdi
    mov $4194304,%esi
    mov $3,%edx
    syscall
    test %rax,%rax
    jnz fail
    movb $0x11,(%r12)
    movb $0x22,4096(%r12)
    movb $0x33,8192(%r12)
    movb $0x44,12288(%r12)
    /* MADV_DONTNEED only middle two pages. */
    mov $28,%eax
    lea 4096(%r12),%rdi
    mov $8192,%esi
    mov $4,%edx
    syscall
    test %rax,%rax
    jnz fail
    mov $27,%eax
    mov %r12,%rdi
    mov $16384,%esi
    lea vec(%rip),%rdx
    syscall
    test %rax,%rax
    jnz fail
    cmpb $1,vec(%rip)
    jne fail
    cmpb $0,vec+1(%rip)
    jne fail
    cmpb $0,vec+2(%rip)
    jne fail
    cmpb $1,vec+3(%rip)
    jne fail
    cmpb $0x11,(%r12)
    jne fail
    cmpb $0,4096(%r12)
    jne fail
    cmpb $0,8192(%r12)
    jne fail
    cmpb $0x44,12288(%r12)
    jne fail
    /* Plain mprotect NONE never means discard. */
    movb $0x55,4096(%r12)
    mov $10,%eax
    lea 4096(%r12),%rdi
    mov $4096,%esi
    xor %edx,%edx
    syscall
    test %rax,%rax
    jnz fail
    mov $10,%eax
    lea 4096(%r12),%rdi
    mov $4096,%esi
    mov $3,%edx
    syscall
    test %rax,%rax
    jnz fail
    cmpb $0x55,4096(%r12)
    jne fail
    /* Anonymous fixed replacement, by contrast, clears contents. */
    mov $9,%eax
    lea 4096(%r12),%rdi
    mov $4096,%esi
    xor %edx,%edx
    mov $0x32,%r10d
    mov $-1,%r8
    xor %r9d,%r9d
    syscall
    cmp %rdi,%rax
    jne fail
    mov $27,%eax
    lea 4096(%r12),%rdi
    mov $4096,%esi
    lea vec(%rip),%rdx
    syscall
    test %rax,%rax
    jnz fail
    cmpb $0,vec(%rip)
    jne fail
    mov $10,%eax
    lea 4096(%r12),%rdi
    mov $4096,%esi
    mov $3,%edx
    syscall
    test %rax,%rax
    jnz fail
    cmpb $0,4096(%r12)
    jne fail
    cmpb $0x11,(%r12)
    jne fail
    cmpb $0x44,12288(%r12)
    jne fail
    /* A shared memfd mapping may not be zeroed/reclaimed by a mapper. */
    mov $319,%eax
    lea fdname(%rip),%rdi
    xor %esi,%esi
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r13
    mov $77,%eax
    mov %r13,%rdi
    mov $8192,%esi
    syscall
    test %rax,%rax
    jnz fail
    mov $9,%eax
    xor %edi,%edi
    mov $8192,%esi
    mov $3,%edx
    mov $1,%r10d
    mov %r13,%r8
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r14
    movb $0x7e,(%r14)
    movb $0x6f,4096(%r14)
    mov $9,%eax
    xor %edi,%edi
    mov $8192,%esi
    mov $3,%edx
    mov $1,%r10d
    mov %r13,%r8
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r15
    cmpb $0x7e,(%r15)
    jne fail
    mov $28,%eax
    lea 4096(%r14),%rdi
    mov $4096,%esi
    mov $4,%edx
    syscall
    test %rax,%rax
    jnz fail
    cmpb $0x7e,(%r14)
    jne fail
    cmpb $0x7e,(%r15)
    jne fail
    cmpb $0x6f,4096(%r14)
    jne fail
    cmpb $0x6f,4096(%r15)
    jne fail
    xor %edi,%edi
    jmp done
fail:
    mov $1,%eax
    mov $1,%edi
    lea bad(%rip),%rsi
    mov $bad_end-bad,%edx
    syscall
    mov $1,%edi
done:
    mov $231,%eax
    syscall
.section .rodata
self:.asciz "/proc/self/exe"
mode:.asciz "child"
fdname:.asciz "discard-shared"
ok:.ascii "DISCARD_PROTECTION_DATA_OK\n"
ok_end:
bad:.ascii "DISCARD_PROTECTION_FAIL\n"
bad_end:
.section .bss
.align 8
args:.space 24
status:.space 4
vec:.space 4
.section .note.GNU-stack,"",@progbits
