/* SPDX-License-Identifier: GPL-2.0-only */
/* Test a different disk ELF with real fork and CLONE_VM/VFORK, then
 * waitid WNOWAIT and final reap. The dbus-daemon must really exit 0. */
.section .text
.global _start
_start:
    mov $10,%r13d
    mov $57,%eax
    syscall
    test %rax,%rax
    js fail
    jz child
    mov %rax,%r12
    call verify
    mov $1,%eax
    mov $1,%edi
    lea waited(%rip),%rsi
    mov $waited_end-waited,%edx
    syscall
    mov $20,%r13d
    mov $435,%eax
    lea clone_args(%rip),%rdi
    mov $88,%esi
    syscall
    test %rax,%rax
    js fail
    jz child
    mov %rax,%r12
    call verify
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    xor %edi,%edi
    jmp finish
child:
    lea target(%rip),%rdi
    lea argv(%rip),%rsi
    lea envp(%rip),%rdx
    mov $59,%eax
    syscall
    jmp fail
verify:
    inc %r13d
    mov $247,%eax
    mov $1,%edi
    mov %r12,%rsi
    lea info(%rip),%rdx
    mov $0x1000004,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    jne fail
    inc %r13d
    cmpl $17,info(%rip)
    jne fail
    cmpl $1,info+8(%rip)
    jne fail
    cmp %r12d,info+16(%rip)
    jne fail
    cmpl $0,info+24(%rip)
    jne fail
    inc %r13d
    mov $247,%eax
    mov $1,%edi
    mov %r12,%rsi
    lea info(%rip),%rdx
    mov $4,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    jne fail
    inc %r13d
    mov $247,%eax
    mov $1,%edi
    mov %r12,%rsi
    lea info(%rip),%rdx
    mov $5,%r10d
    xor %r8d,%r8d
    syscall
    cmp $-10,%rax
    jne fail
    ret
fail:
    mov $1,%eax
    mov $1,%edi
    lea bad(%rip),%rsi
    mov $bad_end-bad,%edx
    syscall
    mov %r13d,%edi
finish:
    mov $60,%eax
    syscall
.section .rodata
target: .asciz "/usr/bin/dbus-daemon"
opt: .asciz "--version"
ok: .ascii "GENERIC_EXEC_WAITID_OK\n"
ok_end:
waited: .ascii "GENERIC_FORK_EXEC_WAITID_OK\n"
waited_end:
bad: .ascii "GENERIC_EXEC_WAITID_FAIL\n"
bad_end:
.section .data
.balign 8
argv: .quad target,opt,0
envp: .quad 0
clone_args: .quad 0x100004100,0,0,0,17,child_stack,65536,0,0,0,0
.section .bss
.balign 16
info: .skip 128
child_stack: .skip 65536
