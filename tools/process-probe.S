/* SPDX-License-Identifier: GPL-2.0-only */
/* Exercise persistent, parent-owned nested fork using the ELF renderer scheduler. */
.section .text
.global _start
_start:
    cmpq $2,(%rsp)
    jae renderer
    mov $257,%eax
    mov $-100,%edi
    lea urandom(%rip),%rsi
    xor %edx,%edx
    syscall
    test %rax,%rax
    js fail
    mov %eax,%ebx
    mov %ebx,%edi
    lea entropy_a(%rip),%rsi
    mov $16,%edx
    xor %eax,%eax
    syscall
    cmp $16,%rax
    jne fail
    mov %ebx,%edi
    lea entropy_b(%rip),%rsi
    mov $16,%edx
    xor %eax,%eax
    syscall
    cmp $16,%rax
    jne fail
    mov entropy_a(%rip),%rax
    cmp entropy_b(%rip),%rax
    jne entropy_ok
    mov entropy_a+8(%rip),%rax
    cmp entropy_b+8(%rip),%rax
    je fail
entropy_ok:
    mov %ebx,%edi
    mov $3,%eax
    syscall
    mov $56,%eax
    mov $17,%edi
    xor %esi,%esi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    js fail
    jnz outer_wait
    lea self(%rip),%rdi
    lea arguments(%rip),%rsi
    mov %rdi,(%rsi)
    lea mode(%rip),%rax
    mov %rax,8(%rsi)
    xor %eax,%eax
    mov %rax,16(%rsi)
    xor %edx,%edx
    mov $59,%eax
    syscall
    jmp fail
outer_wait:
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
    mov $1,%eax
    mov $1,%edi
    lea success_text(%rip),%rsi
    mov $success_end-success_text,%edx
    syscall
    jmp success
renderer:
    mov $53,%eax
    mov $1,%edi
    mov $5,%esi
    xor %edx,%edx
    lea pair(%rip),%r10
    syscall
    test %rax,%rax
    jne fail
    mov $54,%eax
    mov pair(%rip),%edi
    mov $1,%esi
    mov $16,%edx
    lea one(%rip),%r10
    mov $4,%r8d
    syscall
    test %rax,%rax
    jne fail
    mov $39,%eax
    syscall
    mov %eax,%r12d
    mov $56,%eax
    mov $17,%edi
    xor %esi,%esi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    js fail
    jnz inner_wait
    mov $110,%eax
    syscall
    cmp %r12d,%eax
    jne fail
    mov $39,%eax
    syscall
    cmp %r12d,%eax
    je fail
    mov $1,%eax
    mov pair+4(%rip),%edi
    lea token(%rip),%rsi
    mov $1,%edx
    syscall
    cmp $1,%rax
    jne fail
    /* Same genuine sender can queue another packet before the receiver runs. */
    mov $1,%eax
    mov pair+4(%rip),%edi
    lea token2(%rip),%rsi
    mov $1,%edx
    syscall
    cmp $1,%rax
    jne fail
    jmp success
inner_wait:
    mov %rax,%r13
    lea receive_byte(%rip),%rax
    mov %rax,iov(%rip)
    movq $1,iov+8(%rip)
    lea iov(%rip),%rax
    mov %rax,msg+16(%rip)
    movq $1,msg+24(%rip)
    lea control(%rip),%rax
    mov %rax,msg+32(%rip)
    movq $32,msg+40(%rip)
    mov $47,%eax
    mov pair(%rip),%edi
    lea msg(%rip),%rsi
    xor %edx,%edx
    syscall
    cmp $1,%rax
    jne fail
    cmpb $0x42,receive_byte(%rip)
    jne fail
    cmpq $28,control(%rip)
    jne fail
    cmpl $1,control+8(%rip)
    jne fail
    cmpl $2,control+12(%rip)
    jne fail
    cmpl %r13d,control+16(%rip)
    jne fail
    cmpl $1000,control+20(%rip)
    jne fail
    cmpl $1000,control+24(%rip)
    jne fail
    movq $32,msg+40(%rip)
    mov $47,%eax
    mov pair(%rip),%edi
    lea msg(%rip),%rsi
    xor %edx,%edx
    syscall
    cmp $1,%rax
    jne fail
    cmpb $0x43,receive_byte(%rip)
    jne fail
    cmpl %r13d,control+16(%rip)
    jne fail
    mov %r13,%rdi
    mov $61,%eax
    lea result(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    jle fail
    cmpl $0,result(%rip)
    jne fail
success:
    xor %edi,%edi
    mov $60,%eax
    syscall
fail:
    mov $1,%eax
    mov $1,%edi
    lea failure_text(%rip),%rsi
    mov $failure_end-failure_text,%edx
    syscall
    mov $1,%edi
    mov $60,%eax
    syscall
.section .rodata
urandom:.asciz "/dev/urandom"
self:.asciz "/proc/self/exe"
one:.long 1
token:.byte 0x42
token2:.byte 0x43
mode:.asciz "--type=renderer"
success_text:.ascii "NESTED_FORK_OK\n"
success_end:
failure_text:.ascii "NESTED_FORK_FAIL\n"
failure_end:
.section .bss
.balign 8
arguments:.skip 24
result:.skip 4
pair:.skip 8
receive_byte:.skip 8
iov:.skip 16
msg:.skip 56
control:.skip 32
entropy_a:.skip 16
entropy_b:.skip 16
.section .note.GNU-stack,"",@progbits
