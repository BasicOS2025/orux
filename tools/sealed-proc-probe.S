/* SPDX-License-Identifier: GPL-2.0-only */
/* A retained proc-root capability may be reopened read-only at "." after
 * chroot, but absolute paths, traversal, and write flags remain denied. */
.section .text
.global _start
_start:
    mov $257,%eax
    mov $-100,%edi
    lea proc(%rip),%rsi
    mov $0x10000,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r12
    mov $272,%eax
    mov $0x10000000,%edi
    syscall
    test %rax,%rax
    jne fail
    mov $161,%eax
    lea jail(%rip),%rdi
    syscall
    test %rax,%rax
    jne fail
    mov $257,%eax
    mov %r12,%rdi
    lea dot(%rip),%rsi
    mov $0x90000,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r13
    cmp %r12,%r13
    je fail
    mov $262,%eax
    mov %r13,%rdi
    lea threads(%rip),%rsi
    lea statbuf(%rip),%rdx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    jne fail
    cmpq $3,statbuf+16(%rip)
    jne fail
    mov $257,%eax
    mov $-100,%edi
    lea proc(%rip),%rsi
    mov $0x90000,%edx
    xor %r10d,%r10d
    syscall
    cmp $-2,%rax
    jne fail
    mov $257,%eax
    mov %r13,%rdi
    lea escape(%rip),%rsi
    mov $0x80000,%edx
    xor %r10d,%r10d
    syscall
    cmp $-2,%rax
    jne fail
    mov $257,%eax
    mov %r13,%rdi
    lea dot(%rip),%rsi
    mov $0x90001,%edx
    xor %r10d,%r10d
    syscall
    cmp $-2,%rax
    jne fail
    mov $257,%eax
    mov %r13,%rdi
    lea fds(%rip),%rsi
    mov $0x90000,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    js fail
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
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
proc:.asciz "/proc/"
dot:.asciz "."
jail:.asciz "/proc/self/fdinfo"
threads:.asciz "self/task/"
escape:.asciz "../etc/passwd"
fds:.asciz "self/fd/"
ok:.ascii "SEALED_PROC_OK\n"
ok_end:
bad:.ascii "SEALED_PROC_FAIL\n"
bad_end:
.section .bss
.balign 8
statbuf:.skip 144
.section .note.GNU-stack,"",@progbits
