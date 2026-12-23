/* SPDX-License-Identifier: GPL-2.0-only */
/* Eight simultaneous live processes, high-FD epoll registrations and
 * copied epoll bounds. Workers wait for real socket data, not a timer. */
.section .text
.global _start
_start:
    cmpq $2,(%rsp)
    jae worker
    mov $53,%eax
    mov $1,%edi
    mov $0x801,%esi
    xor %edx,%edx
    lea pair(%rip),%r10
    syscall
    test %rax,%rax
    jne fail
    cmpl $3,pair(%rip)
    jne fail
    cmpl $4,pair+4(%rip)
    jne fail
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
    lea args(%rip),%rsi
    mov %rdi,(%rsi)
    lea mode(%rip),%rax
    mov %rax,8(%rsi)
    movq $0,16(%rsi)
    mov $59,%eax
    xor %edx,%edx
    syscall
    jmp fail
record:
    lea pids(%rip),%rdx
    mov %rax,(%rdx,%r12,8)
    inc %r12d
    cmp $8,%r12d
    jb spawn
    mov $1,%eax
    mov $3,%edi
    lea bytes(%rip),%rsi
    mov $8,%edx
    syscall
    cmp $8,%rax
    jne fail
    xor %r12d,%r12d
wait_one:
    lea pids(%rip),%rdx
    mov (%rdx,%r12,8),%rdi
    mov $61,%eax
    lea result(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    cmp $0,%rax
    jle fail
    cmpl $0,result(%rip)
    jne fail
    inc %r12d
    cmp $8,%r12d
    jb wait_one
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    jmp success
worker:
    mov $72,%eax
    mov $4,%edi
    xor %esi,%esi
    mov $400,%edx
    syscall
    cmp $400,%rax
    jne fail
    mov $291,%eax
    xor %edi,%edi
    syscall
    test %rax,%rax
    js fail
    mov %eax,%r13d
    mov $233,%eax
    mov %r13d,%edi
    mov $1,%esi
    mov $400,%edx
    lea event(%rip),%r10
    syscall
    test %rax,%rax
    jne fail
    mov $72,%eax
    mov %r13d,%edi
    xor %esi,%esi
    mov $401,%edx
    syscall
    cmp $401,%rax
    jne fail
    mov $3,%eax
    mov %r13d,%edi
    syscall
    test %rax,%rax
    jne fail
await_event:
    mov $232,%eax
    mov $401,%edi
    lea ready(%rip),%rsi
    mov $1,%edx
    mov $-1,%r10d
    syscall
    cmp $1,%rax
    jne fail
    testl $1,ready(%rip)
    jz fail
    cmpl $0x5a9c8e7d,ready+4(%rip)
    jne fail
    xor %eax,%eax
    mov $400,%edi
    lea token(%rip),%rsi
    mov $1,%edx
    syscall
    cmp $-11,%rax
    je await_event
    cmp $1,%rax
    jne fail
    mov $233,%eax
    mov $401,%edi
    mov $2,%esi
    mov $400,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    jne fail
    /* No registration remains; a timeout-zero poll must return no event. */
    mov $232,%eax
    mov $401,%edi
    lea ready(%rip),%rsi
    mov $1,%edx
    xor %r10d,%r10d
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
bytes:.ascii "12345678"
event:.long 1
      .quad 0x5a9c8e7d
ok:.ascii "EPOLL_CAPACITY_OK\n"
ok_end:
bad:.ascii "EPOLL_CAPACITY_FAIL\n"
bad_end:
.section .bss
.balign 8
pair:.skip 8
pids:.skip 64
args:.skip 24
result:.skip 4
ready:.skip 12
token:.skip 1
.section .note.GNU-stack,"",@progbits
