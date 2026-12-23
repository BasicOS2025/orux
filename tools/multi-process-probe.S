/* SPDX-License-Identifier: GPL-2.0-only */
/* Four separately launched processes with distinct real PID and wait status. */
.section .text
.global _start
_start:
    cmpq $2,(%rsp)
    jae renderer
    mov $3,%r13d
batch:
    xor %r12d,%r12d
spawn:
    mov $56,%eax
    mov $17,%edi
    xor %esi,%esi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    js fail
    jnz record
    lea self(%rip),%rdi
    lea arguments(%rip),%rsi
    mov %rdi,(%rsi)
    lea mode(%rip),%rax
    mov %rax,8(%rsi)
    movq $0,16(%rsi)
    xor %edx,%edx
    mov $59,%eax
    syscall
    jmp fail
record:
    lea pids(%rip),%rdx
    mov %rax,(%rdx,%r12,8)
    inc %r12d
    cmp $4,%r12d
    jb spawn
    xor %r12d,%r12d
wait_one:
    lea pids(%rip),%rdx
    mov (%rdx,%r12,8),%rdi
    mov $61,%eax
    lea result(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    jle fail
    cmpl $0,result(%rip)
    jne fail
    inc %r12d
    cmp $4,%r12d
    jb wait_one
    dec %r13d
    jnz batch
    mov $1,%eax
    mov $1,%edi
    lea done(%rip),%rsi
    mov $done_end-done,%edx
    syscall
    jmp success
renderer:
    mov $35,%eax
    lea delay(%rip),%rdi
    xor %esi,%esi
    syscall
    test %rax,%rax
    jne fail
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
.balign 8
delay:.quad 0,50000000
done:.ascii "MULTI_PROCESS_OK\n"
done_end:
bad:.ascii "MULTI_PROCESS_FAIL\n"
bad_end:
.section .bss
.balign 8
pids:.skip 32
arguments:.skip 24
result:.skip 4
.section .note.GNU-stack,"",@progbits
