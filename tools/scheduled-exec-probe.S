/* SPDX-License-Identifier: GPL-2.0-only */
/* A scheduled real child forks a second process, which must replace its
 * own ELF image and retain PID/parent relationship until waitid reaps it. */
.section .text
.global _start
_start:
    cmpq $2,(%rsp)
    jae scheduled_parent
    mov $57,%eax
    syscall
    test %rax,%rax
    js fail
    jnz waitchild
    lea self(%rip),%rdi
    lea self_argv(%rip),%rsi
    lea envp(%rip),%rdx
    mov $59,%eax
    syscall
    jmp fail
scheduled_parent:
    mov $57,%eax
    syscall
    test %rax,%rax
    js fail
    jnz waitchild
    lea target(%rip),%rdi
    lea argv(%rip),%rsi
    lea envp(%rip),%rdx
    mov $59,%eax
    syscall
    jmp fail
waitchild:
    mov %rax,%r12
    mov $247,%eax
    mov $1,%edi
    mov %r12,%rsi
    lea info(%rip),%rdx
    mov $4,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    jne fail
    cmpl $17,info(%rip)
    jne fail
    cmpl $1,info+8(%rip)
    jne fail
    cmp %r12d,info+16(%rip)
    jne fail
    cmpl $0,info+24(%rip)
    jne fail
    cmpq $2,(%rsp)
    jae success
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
success:
    xor %edi,%edi
    jmp finish
fail:
    mov $1,%edi
finish:
    mov $60,%eax
    syscall
.section .rodata
self: .asciz "/proc/self/exe"
mode: .asciz "child"
target: .asciz "/usr/bin/dbus-daemon"
version: .asciz "--version"
ok: .ascii "SCHEDULED_EXEC_WAITID_OK\n"
ok_end:
.section .data
.balign 8
self_argv: .quad self,mode,0
argv: .quad target,version,0
envp: .quad 0
.section .bss
info: .skip 128
