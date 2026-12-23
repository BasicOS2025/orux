/* SPDX-License-Identifier: GPL-2.0-only */
/* The initial Linux thread exits; a real worker survives and reports success. */
.section .text
.global _start
_start:
    mov $56,%eax
    mov $0x10900,%edi
    lea stack_end(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    js fail
    jz worker
    movl $1,started(%rip)
    xor %edi,%edi
    mov $60,%eax
    syscall
    jmp fail
worker:
    mov $35,%eax
    lea delay(%rip),%rdi
    xor %esi,%esi
    syscall
    test %rax,%rax
    jne fail
    cmpl $1,started(%rip)
    jne fail
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    xor %edi,%edi
    mov $231,%eax
    syscall
fail:
    mov $1,%eax
    mov $1,%edi
    lea bad(%rip),%rsi
    mov $bad_end-bad,%edx
    syscall
    mov $1,%edi
    mov $231,%eax
    syscall
.section .rodata
.balign 8
delay:.quad 0,100000000
ok:.ascii "MAIN_THREAD_EXIT_OK\n"
ok_end:
bad:.ascii "MAIN_THREAD_EXIT_FAIL\n"
bad_end:
.section .bss
.balign 16
started:.skip 4
.balign 16
stack:.skip 65536
stack_end:
.section .note.GNU-stack,"",@progbits
