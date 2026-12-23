/* SPDX-License-Identifier: GPL-2.0-only */
/* Append 512 pages; verify both ends of every page after sequential growth. */
.section .text
.global _start
_start:
    mov $2,%eax
    lea path(%rip),%rdi
    mov $0x242,%esi
    mov $0600,%edx
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r12
    xor %r13d,%r13d
append:
    lea buffer(%rip),%rsi
    mov %r13w,(%rsi)
    mov %r13w,4094(%rsi)
    mov $1,%eax
    mov %r12,%rdi
    mov $4096,%edx
    syscall
    cmp $4096,%rax
    jne fail
    inc %r13d
    cmp $512,%r13d
    jne append
    mov $8,%eax
    mov %r12,%rdi
    xor %esi,%esi
    xor %edx,%edx
    syscall
    test %rax,%rax
    jne fail
    xor %r13d,%r13d
verify:
    xor %eax,%eax
    mov %r12,%rdi
    lea buffer(%rip),%rsi
    mov $4096,%edx
    syscall
    cmp $4096,%rax
    jne fail
    cmp %r13w,(%rsi)
    jne fail
    cmp %r13w,4094(%rsi)
    jne fail
    inc %r13d
    cmp $512,%r13d
    jne verify
    xor %eax,%eax
    mov %r12,%rdi
    lea buffer(%rip),%rsi
    mov $1,%edx
    syscall
    test %rax,%rax
    jne fail
    mov $3,%eax
    mov %r12,%rdi
    syscall
    mov $87,%eax
    lea path(%rip),%rdi
    syscall
    mov $1,%eax
    mov $1,%edi
    lea success(%rip),%rsi
    mov $success_end-success,%edx
    syscall
    xor %edi,%edi
    jmp finish
fail:
    mov $1,%eax
    mov $1,%edi
    lea failure(%rip),%rsi
    mov $failure_end-failure,%edx
    syscall
    mov $1,%edi
finish:
    mov $231,%eax
    syscall
.section .rodata
path:.asciz "/tmp/basicos-growth-probe"
success:.ascii "TMP_GROWTH_OK\n"
success_end:
failure:.ascii "TMP_GROWTH_FAIL\n"
failure_end:
.section .bss
.balign 16
buffer:.skip 4096
.section .note.GNU-stack,"",@progbits
