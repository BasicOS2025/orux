/* SPDX-License-Identifier: GPL-2.0-only */
/* Pathname AF_UNIX sockets carry real mode and enforce connect access. */
.section .text
.global _start
_start:
    mov $41,%eax
    mov $1,%edi
    mov $1,%esi
    xor %edx,%edx
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r12
    mov $49,%eax
    mov %r12,%rdi
    lea address(%rip),%rsi
    mov $address_end-address,%edx
    syscall
    test %rax,%rax
    jne fail
    mov $50,%eax
    mov %r12,%rdi
    mov $1,%esi
    syscall
    test %rax,%rax
    jne fail
    mov $90,%eax
    lea path(%rip),%rdi
    xor %esi,%esi
    syscall
    test %rax,%rax
    jne fail
    mov $4,%eax
    lea path(%rip),%rdi
    lea state(%rip),%rsi
    syscall
    test %rax,%rax
    jne fail
    cmpl $0xC000,state+24(%rip)
    jne fail
    mov $41,%eax
    mov $1,%edi
    mov $1,%esi
    xor %edx,%edx
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r13
    mov $42,%eax
    mov %r13,%rdi
    lea address(%rip),%rsi
    mov $address_end-address,%edx
    syscall
    cmp $-13,%rax
    jne fail
    mov $90,%eax
    lea path(%rip),%rdi
    mov $0777,%esi
    syscall
    test %rax,%rax
    jne fail
    mov $42,%eax
    mov %r13,%rdi
    lea address(%rip),%rsi
    mov $address_end-address,%edx
    syscall
    test %rax,%rax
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
address: .short 1
path: .asciz "/tmp/basicos-mode-probe"
address_end:
ok: .ascii "UNIX_SOCKET_MODE_OK\n"
ok_end:
.section .bss
.balign 8
state: .skip 144
