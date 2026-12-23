/* SPDX-License-Identifier: GPL-2.0-only */
/* One scheduled single-thread child sleeps eight actual seconds while a
 * second child exits. It must not hold up the other child. */
.section .text
.global _start
_start:
    cmpq $3,(%rsp)
    jae child
    xor %r13d,%r13d
    call spawn
    mov %rax,%r12
    mov $1,%r13d
    call spawn
    mov %rax,%r15
    mov %r15,%rdi
    call wait_one
    /* Fast child exited; the genuinely sleeping child must still be live. */
    mov $61,%eax
    mov %r12,%rdi
    lea status(%rip),%rsi
    mov $1,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    jne fail
    mov %r12,%rdi
    call wait_one
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    jmp success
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
    jnz spawned
    lea self(%rip),%rdi
    lea args(%rip),%rsi
    mov %rdi,(%rsi)
    lea mode(%rip),%rax
    mov %rax,8(%rsi)
    lea slow(%rip),%rax
    test %r13d,%r13d
    jz setarg
    lea fast(%rip),%rax
setarg:
    mov %rax,16(%rsi)
    movq $0,24(%rsi)
    mov $59,%eax
    xor %edx,%edx
    syscall
    jmp fail
spawned:
    ret
child:
    mov 24(%rsp),%rax
    cmpb $102,(%rax)
    je success
    call monotime
    mov %rax,%r14
    mov $35,%eax
    lea delay(%rip),%rdi
    xor %esi,%esi
    syscall
    test %rax,%rax
    jne fail
    call monotime
    sub %r14,%rax
    movabs $8000000000,%rcx
    cmp %rcx,%rax
    jb fail
    jmp success
monotime:
    mov $228,%eax
    mov $1,%edi
    lea stamp(%rip),%rsi
    syscall
    test %rax,%rax
    jne fail
    mov stamp(%rip),%rax
    imul $1000000000,%rax,%rax
    add stamp+8(%rip),%rax
    ret
wait_one:
    mov $61,%eax
    lea status(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    jle fail
    cmpl $0,status(%rip)
    jne fail
    ret
success:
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
self:.asciz "/proc/self/exe"
mode:.asciz "--type=renderer"
slow:.asciz "slow"
fast:.asciz "fast"
.balign 8
delay:.quad 8,0
ok:.ascii "SCHEDULED_SLEEP_OK\n"
ok_end:
bad:.ascii "SCHEDULED_SLEEP_FAIL\n"
bad_end:
.section .bss
.balign 8
args:.skip 32
stamp:.skip 16
status:.skip 4
.section .note.GNU-stack,"",@progbits
