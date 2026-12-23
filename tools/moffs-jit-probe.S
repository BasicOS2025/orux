/* SPDX-License-Identifier: GPL-2.0-only */
/* Actual high JIT code using x86-64 MOV moffs64, its operand-size
 * variants, and 32-bit address override. */
.section .text
.global _start
_start:
    mov $9,%eax
    xor %edi,%edi
    mov $0x10000000,%esi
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
    mov $8192,%esi
    mov $7,%edx
    syscall
    test %rax,%rax
    jne fail
    lea 4096(%r12),%r13
    movabs $0x1122334455667788,%r14
    mov %r14,(%r13)
    movw $0xa148,(%r12)
    mov %r13,2(%r12)
    movb $0xc3,10(%r12)
    call *%r12
    cmp %r14,%rax
    jne fail
    movw $0xa348,(%r12)
    movabs $0x99aabbccddeeff00,%rax
    mov %rax,%r14
    call *%r12
    cmp %r14,(%r13)
    jne fail
    movb $0xa1,(%r12)
    mov %r13,1(%r12)
    movb $0xc3,9(%r12)
    mov $-1,%rax
    call *%r12
    mov $0xddeeff00,%edx
    cmp %rdx,%rax
    jne fail
    movw $0xa166,(%r12)
    mov %r13,2(%r12)
    movb $0xc3,10(%r12)
    movabs $0x1122334455667788,%rax
    call *%r12
    movabs $0x112233445566ff00,%rdx
    cmp %rdx,%rax
    jne fail
    movb $0xa0,(%r12)
    mov %r13,1(%r12)
    movb $0xc3,9(%r12)
    movabs $0x1122334455667788,%rax
    call *%r12
    movabs $0x1122334455667700,%rdx
    cmp %rdx,%rax
    jne fail
    movw $0xa267,(%r12)
    lea lowbyte(%rip),%rdx
    mov %edx,2(%r12)
    movb $0xc3,6(%r12)
    mov $0x5a,%eax
    call *%r12
    cmpb $0x5a,lowbyte(%rip)
    jne fail
    movw $0x4867,(%r12)
    movb $0xa1,2(%r12)
    lea lowword(%rip),%rdx
    mov %edx,3(%r12)
    movb $0xc3,7(%r12)
    movabs $0x123456789abcdef0,%rax
    mov %rax,lowword(%rip)
    call *%r12
    movabs $0x123456789abcdef0,%rdx
    cmp %rdx,%rax
    jne fail
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    xor %edi,%edi
    jmp finish
fail:
    mov $1,%eax
    mov $1,%edi
    lea bad(%rip),%rsi
    mov $bad_end-bad,%edx
    syscall
    mov $1,%edi
finish:
    mov $60,%eax
    syscall
.section .rodata
ok:.ascii "MOFFS_JIT_OK\n"
ok_end:
bad:.ascii "MOFFS_JIT_FAIL\n"
bad_end:
.section .bss
.balign 8
lowword:.skip 8
lowbyte:.skip 1
.section .note.GNU-stack,"",@progbits
