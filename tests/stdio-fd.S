/* SPDX-License-Identifier: GPL-2.0-only */
.section .text
.global _start
_start:
    xor %r12d,%r12d
check_fd:
    mov $72,%eax
    mov %r12d,%edi
    mov $1,%esi
    syscall
    test %rax,%rax
    jne fail
    inc %r12d
    cmp $3,%r12d
    jb check_fd
    mov $72,%eax
    xor %edi,%edi
    mov $2,%esi
    mov $1,%edx
    syscall
    test %rax,%rax
    jne fail
    mov $72,%eax
    xor %edi,%edi
    mov $1,%esi
    syscall
    cmp $1,%rax
    jne fail
    mov $72,%eax
    xor %edi,%edi
    mov $2,%esi
    xor %edx,%edx
    syscall
    test %rax,%rax
    jne fail
    mov $72,%eax
    xor %edi,%edi
    mov $1,%esi
    syscall
    test %rax,%rax
    jne fail
    mov $3,%eax
    xor %edi,%edi
    syscall
    test %rax,%rax
    jne fail
    mov $72,%eax
    xor %edi,%edi
    mov $1,%esi
    syscall
    cmp $-9,%rax
    jne fail
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    xor %edi,%edi
    jmp done
fail:
    mov $1,%edi
done:
    mov $60,%eax
    syscall
.section .rodata
ok:.ascii "STDIO_FD_FLAGS_OK\n"
ok_end:
.section .note.GNU-stack,"",@progbits
