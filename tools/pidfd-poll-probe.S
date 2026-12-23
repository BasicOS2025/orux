/* SPDX-License-Identifier: GPL-2.0-only */
/* Qt forkfd uses CLONE_PIDFD, poll then waitid(P_PIDFD). Verify identity
 * survives PID slot reuse, and verify clone3's descriptor output too. */
.section .text
.global _start
_start:
    mov $247,%eax
    mov $3,%edi
    mov $0x7fffffff,%esi
    xor %edx,%edx
    mov $5,%r10d
    xor %r8d,%r8d
    syscall
    cmp $-9,%rax
    jne fail
    mov $56,%eax
    mov $0x1011,%edi
    xor %esi,%esi
    lea oldfd(%rip),%rdx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    js fail
    jz child
    mov %rax,%r12
    mov oldfd(%rip),%edi
    call verify
    mov $435,%eax
    lea clone_args(%rip),%rdi
    mov $88,%esi
    syscall
    test %rax,%rax
    js fail
    jz child
    cmp %r12,%rax
    jne fail
    mov $247,%eax
    mov $3,%edi
    mov oldfd(%rip),%esi
    lea info(%rip),%rdx
    mov $5,%r10d
    xor %r8d,%r8d
    syscall
    cmp $-10,%rax
    jne fail
    mov newfd(%rip),%edi
    call verify
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    xor %edi,%edi
    jmp finish
child:
    mov $42,%edi
    jmp finish
verify:
    mov %edi,%r13d
    mov %edi,pollfd(%rip)
    movw $1,pollfd+4(%rip)
    mov $7,%eax
    lea pollfd(%rip),%rdi
    mov $1,%esi
    mov $1000,%edx
    syscall
    cmp $1,%rax
    jne fail
    testw $1,pollfd+6(%rip)
    jz fail
    mov $247,%eax
    mov $3,%edi
    mov %r13d,%esi
    lea info(%rip),%rdx
    mov $4,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    jne fail
    cmpl $1,info+8(%rip)
    jne fail
    cmpl $42,info+24(%rip)
    jne fail
    ret
fail:
    mov $1,%edi
finish:
    mov $60,%eax
    syscall
.section .data
.balign 8
clone_args: .quad 0x1000,newfd,0,0,17,0,0,0,0,0,0
oldfd: .long -1
newfd: .long -1
pollfd: .long 0
.short 0,0
.section .bss
info: .skip 128
.section .rodata
ok: .ascii "PIDFD_CLONE_POLL_WAIT_OK\n"
ok_end:
