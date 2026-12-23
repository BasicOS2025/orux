/* SPDX-License-Identifier: GPL-2.0-only */
/* Root reserves 1120MiB and forks/execs using physically disjoint scratch.
 * At 3GiB, the retired 1024MiB high region must split: two live
 * independent child processes fit only if the exec leaves a suffix. */
.section .text
.global _start
_start:
    cmpq $2,(%rsp)
    jae large_parent
    mov $9,%eax
    xor %edi,%edi
    mov $0x46000000,%esi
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
    mov $0x46000000,%esi
    mov $3,%edx
    syscall
    test %rax,%rax
    jne fail
    movb $0x71,(%r12)
    movb $0x72,0x45ffffff(%r12)
    mov $56,%eax
    mov $17,%edi
    xor %esi,%esi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    js fail
    jnz root_wait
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
root_wait:
    mov %rax,%rdi
    call wait_child
    cmpb $0x71,(%r12)
    jne fail
    cmpb $0x72,0x45ffffff(%r12)
    jne fail
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    jmp success
large_parent:
    mov $9,%eax
    xor %edi,%edi
    mov $0x1d000000,%esi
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
    mov $0x1d000000,%esi
    mov $3,%edx
    syscall
    test %rax,%rax
    jne fail
    movb $0x43,(%r12)
    movb $0x45,0x1cffffff(%r12)
    mov $56,%eax
    mov $17,%edi
    xor %esi,%esi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    js fail
    jnz parent_wait
    cmpb $0x43,(%r12)
    jne fail
    cmpb $0x45,0x1cffffff(%r12)
    jne fail
    movb $0x52,(%r12)
    movb $0x54,0x1cffffff(%r12)
    jmp success
parent_wait:
    mov %rax,%rdi
    call wait_child
    cmpb $0x43,(%r12)
    jne fail
    cmpb $0x45,0x1cffffff(%r12)
    jne fail
    jmp success
wait_child:
    mov $61,%eax
    lea result(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    jle fail
    cmpl $0,result(%rip)
    jne fail
    ret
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
ok:.ascii "RETIRED_SPLIT_OK\n"
ok_end:
bad:.ascii "RETIRED_SPLIT_FAIL\n"
bad_end:
.section .bss
.balign 8
args:.skip 24
result:.skip 4
.section .note.GNU-stack,"",@progbits
