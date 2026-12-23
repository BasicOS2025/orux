/* SPDX-License-Identifier: GPL-2.0-only */
/* Force a root fork whose private backing exceeds remaining low memory.
 * The independent high physical scratch copy must preserve parent values. */
.section .text
.global _start
_start:
    cmpq $2,(%rsp)
    jae success
    mov $9,%eax
    xor %edi,%edi
    mov $0x40000000,%esi
    xor %edx,%edx
    mov $0x22,%r10d
    mov $-1,%r8d
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r12
    mov %rax,%rdi
    mov $10,%eax
    mov $0x40000000,%esi
    mov $3,%edx
    syscall
    test %rax,%rax
    jne fail
    movb $0x31,(%r12)
    movb $0x32,0x3fffffff(%r12)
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
    cmpb $0x31,(%r12)
    jne fail
    cmpb $0x32,0x3fffffff(%r12)
    jne fail
    movb $0x61,(%r12)
    movb $0x62,0x3fffffff(%r12)
    jmp success
parent:
    mov %rax,%rdi
    mov $61,%eax
    lea result(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    jle fail
    cmpl $0,result(%rip)
    jne fail
    cmpb $0x31,(%r12)
    jne fail
    cmpb $0x32,0x3fffffff(%r12)
    jne fail
    /* Repeat fork and exec a real new image; old scratch can be reused. */
    mov $56,%eax
    mov $17,%edi
    xor %esi,%esi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    js fail
    jnz exec_wait
    lea self(%rip),%rdi
    lea args(%rip),%rsi
    mov %rdi,(%rsi)
    lea mode(%rip),%rax
    mov %rax,8(%rsi)
    movq $0,16(%rsi)
    mov $59,%eax
    xor %edx,%edx
    syscall
    jmp fail
exec_wait:
    mov %rax,%rdi
    mov $61,%eax
    lea result(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    jle fail
    cmpl $0,result(%rip)
    jne fail
    cmpb $0x31,(%r12)
    jne fail
    cmpb $0x32,0x3fffffff(%r12)
    jne fail
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
success:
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
self:.asciz "/proc/self/exe"
mode:.asciz "--type=renderer"
ok:.ascii "ROOT_FORK_SCRATCH_OK\n"
ok_end:
bad:.ascii "ROOT_FORK_SCRATCH_FAIL\n"
bad_end:
.section .bss
.balign 4
result:.skip 4
.balign 8
args:.skip 24
.section .note.GNU-stack,"",@progbits
