/* SPDX-License-Identifier: GPL-2.0-only */
/* Genuine Linux-style seccomp TRAP delivery on alternate stack. The
 * forbidden syscall must not execute; guest handler checks SIGSYS
 * fields, edits saved RAX, and returns through rt_sigreturn. */
.section .text
.global _start
_start:
    lea alternate(%rip),%rax
    lea stackinfo(%rip),%rdi
    mov %rax,(%rdi)
    movq $0,8(%rdi)
    movq $8192,16(%rdi)
    mov $131,%eax
    xor %esi,%esi
    syscall
    test %rax,%rax
    jne fail
    lea action(%rip),%rsi
    lea handler(%rip),%rax
    mov %rax,(%rsi)
    movq $0x0c000004,8(%rsi)
    lea restorer(%rip),%rax
    mov %rax,16(%rsi)
    movq $0,24(%rsi)
    mov $13,%eax
    mov $31,%edi
    xor %edx,%edx
    mov $8,%r10d
    syscall
    test %rax,%rax
    jne fail
    mov $157,%eax
    mov $38,%edi
    mov $1,%esi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    jne fail
    lea program(%rip),%rdx
    movw $6,(%rdx)
    lea filter(%rip),%rax
    mov %rax,8(%rdx)
    mov $317,%eax
    mov $1,%edi
    xor %esi,%esi
    syscall
    test %rax,%rax
    jne fail
    movq $0x11223344,mask(%rip)
    mov $2,%r12d
again:
    mov $204,%eax
    xor %edi,%edi
    mov $8,%esi
    lea mask(%rip),%rdx
    syscall
    cmp $12345,%rax
    jne fail
    cmpq $0x11223344,mask(%rip)
    jne fail
    dec %r12d
    jnz again
    mov $257,%eax
    mov $-100,%rdi
    lea testpath(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    cmp $-13,%rax
    jne fail
    cmpl $3,handled(%rip)
    jne fail
    mov $14,%eax
    xor %edi,%edi
    xor %esi,%esi
    lea sigmask(%rip),%rdx
    mov $8,%r10d
    syscall
    test %rax,%rax
    jne fail
    cmpq $0,sigmask(%rip)
    jne fail
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    xor %edi,%edi
    jmp finish
handler:
    cmp $31,%edi
    jne fail
    cmpl $31,(%rsi)
    jne fail
    cmpl $1,8(%rsi)
    jne fail
    cmpl $0xc000003e,28(%rsi)
    jne fail
    mov 16(%rsi),%rax
    cmp 168(%rdx),%rax
    jne fail
    lea alternate(%rip),%rax
    cmp %rax,%rsp
    jb fail
    add $8192,%rax
    cmp %rax,%rsp
    jae fail
    incl handled(%rip)
    cmpl $204,24(%rsi)
    jne isopen
    cmpl $42,4(%rsi)
    jne fail
    cmpq $204,144(%rdx)
    jne fail
    movq $12345,144(%rdx)
    ret
isopen:
    cmpl $257,24(%rsi)
    jne fail
    cmpl $43,4(%rsi)
    jne fail
    cmpq $257,144(%rdx)
    jne fail
    movq $-13,144(%rdx)
    ret
restorer:
    mov $15,%eax
    syscall
    ud2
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
.balign 8
filter:
    .short 0x20
    .byte 0,0
    .long 0
    .short 0x15
    .byte 0,1
    .long 204
    .short 0x06
    .byte 0,0
    .long 0x0003002a
    .short 0x15
    .byte 0,1
    .long 257
    .short 0x06
    .byte 0,0
    .long 0x0003002b
    .short 0x06
    .byte 0,0
    .long 0x7fff0000
testpath:.asciz "/proc/self/status"
ok:.ascii "SECCOMP_SIGSYS_OK\n"
ok_end:
bad:.ascii "SECCOMP_SIGSYS_FAIL\n"
bad_end:
.section .bss
.balign 16
action:.skip 32
stackinfo:.skip 24
program:.skip 16
mask:.skip 8
sigmask:.skip 8
handled:.skip 4
.balign 16
alternate:.skip 8192
.section .note.GNU-stack,"",@progbits
