/* SPDX-License-Identifier: GPL-2.0-only */
/* Real nested process thread TID and exact proc lifetime. */
.section .text
.global _start
_start:
    cmpq $2,(%rsp)
    jae outer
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
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    jmp success
outer:
    mov $56,%eax
    mov $17,%edi
    xor %esi,%esi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    js fail
    jz nested
    mov %rax,%rdi
    call wait_child
    jmp success
nested:
    mov $186,%eax
    syscall
    mov %eax,%r13d
    mov $56,%eax
    mov $0x10900,%edi
    lea stack_end(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    js fail
    jz worker
    cmp %r13d,%eax
    je fail
    mov %eax,%r14d
    /* Construct own thread path, decimal TID, with trailing slash. */
    lea digits_end(%rip),%rdi
    movb $0,(%rdi)
    dec %rdi
    movb $47,(%rdi)
    mov %r14d,%eax
    mov $10,%ecx
digit:
    xor %edx,%edx
    div %ecx
    add $48,%dl
    dec %rdi
    mov %dl,(%rdi)
    test %eax,%eax
    jnz digit
    /* Copy precisely 16 bytes of "/proc/self/task/" before the digits. */
    sub $16,%rdi
    mov %rdi,%r15
    lea prefix(%rip),%rsi
    mov $16,%ecx
    rep movsb
    mov $262,%eax
    mov $-100,%edi
    mov %r15,%rsi
    lea statbuf(%rip),%rdx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    jne fail
    movl $1,stop(%rip)
    mov $35,%eax
    lea delay(%rip),%rdi
    xor %esi,%esi
    syscall
    test %rax,%rax
    jne fail
    mov $262,%eax
    mov $-100,%edi
    mov %r15,%rsi
    lea statbuf(%rip),%rdx
    xor %r10d,%r10d
    syscall
    cmp $-2,%rax
    jne fail
    jmp success
worker:
    mov $186,%eax
    syscall
    cmp %r13d,%eax
    je fail
worker_wait:
    cmpl $1,stop(%rip)
    je success
    mov $24,%eax
    syscall
    jmp worker_wait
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
prefix:.ascii "/proc/self/task/"
.balign 8
delay:.quad 0,2000000
ok:.ascii "THREAD_PROC_LIFETIME_OK\n"
ok_end:
bad:.ascii "THREAD_PROC_LIFETIME_FAIL\n"
bad_end:
.section .bss
.balign 8
args:.skip 24
result:.skip 4
stop:.skip 4
statbuf:.skip 144
pathbuf:.skip 32
digits_end:.skip 1
.balign 16
stack:.skip 8192
stack_end:
.section .note.GNU-stack,"",@progbits
