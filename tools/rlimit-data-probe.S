/* SPDX-License-Identifier: GPL-2.0-only */
.section .text
.global _start
_start:
    mov $302,%eax
    xor %edi,%edi
    mov $2,%esi
    lea zero(%rip),%rdx
    lea old(%rip),%r10
    syscall
    test %rax,%rax
    jne fail
    cmpq $-1,old(%rip)
    jne fail
    cmpq $-1,old+8(%rip)
    jne fail
    mov $97,%eax
    mov $2,%edi
    lea got(%rip),%rsi
    syscall
    test %rax,%rax
    jne fail
    cmpq $0,got(%rip)
    jne fail
    cmpq $0,got+8(%rip)
    jne fail
    mov $302,%eax
    xor %edi,%edi
    mov $2,%esi
    lea one(%rip),%rdx
    xor %r10d,%r10d
    syscall
    cmp $-1,%rax
    jne fail
    mov $9,%eax
    xor %edi,%edi
    mov $4096,%esi
    mov $3,%edx
    mov $0x22,%r10d
    mov $-1,%r8d
    xor %r9d,%r9d
    syscall
    cmp $-12,%rax
    jne fail
    mov $9,%eax
    xor %edi,%edi
    mov $0x4000000,%esi
    xor %edx,%edx
    mov $0x22,%r10d
    mov $-1,%r8d
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%rdi
    mov $10,%eax
    mov $4096,%esi
    mov $3,%edx
    syscall
    cmp $-12,%rax
    jne fail
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    xor %edi,%edi
    mov $60,%eax
    syscall
fail:
    mov $1,%eax
    mov $1,%edi
    lea bad(%rip),%rsi
    mov $bad_end-bad,%edx
    syscall
    mov $1,%edi
    mov $60,%eax
    syscall
.section .rodata
.balign 8
zero:.quad 0,0
one:.quad 1,1
ok:.ascii "RLIMIT_DATA_OK\n"
ok_end:
bad:.ascii "RLIMIT_DATA_FAIL\n"
bad_end:
.section .bss
.balign 8
old:.skip 16
got:.skip 16
.section .note.GNU-stack,"",@progbits
