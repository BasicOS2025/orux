/* SPDX-License-Identifier: GPL-2.0-only */
.section .text
.global _start
_start:
    mov $4,%eax
    lea executable(%rip),%rdi
    lea state(%rip),%rsi
    syscall
    test %rax,%rax
    jne fail
    cmpl $0100755,state+24(%rip)
    jne fail
    mov $21,%eax
    lea executable(%rip),%rdi
    mov $1,%esi
    syscall
    test %rax,%rax
    jne fail
    mov $4,%eax
    lea config(%rip),%rdi
    lea state(%rip),%rsi
    syscall
    test %rax,%rax
    jne fail
    cmpl $0100644,state+24(%rip)
    jne fail
    mov $21,%eax
    lea config(%rip),%rdi
    mov $1,%esi
    syscall
    cmp $-13,%rax
    jne fail
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    xor %edi,%edi
    jmp finish
fail:
    mov $1,%edi
finish:
    mov $60,%eax
    syscall
.section .rodata
executable: .asciz "/usr/bin/lxqt-panel"
config: .asciz "/etc/xdg/lxqt/lxqt.conf"
ok: .ascii "ELF_EXEC_MODE_OK\n"
ok_end:
.section .bss
.balign 8
state: .skip 144
