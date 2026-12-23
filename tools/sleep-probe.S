/* SPDX-License-Identifier: GPL-2.0-only */
/* A real timed sleep must complete, even when the only other thread exited. */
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
    jnz main
    movl $1,done(%rip)
    xor %edi,%edi
    mov $60,%eax
    syscall
main:
    cmpl $1,done(%rip)
    je wait_time
    mov $39,%eax
    syscall
    jmp main
wait_time:
    mov $228,%eax
    mov $1,%edi
    lea before(%rip),%rsi
    syscall
    test %rax,%rax
    jne fail
    mov $35,%eax
    lea delay(%rip),%rdi
    xor %esi,%esi
    syscall
    test %rax,%rax
    jne fail
    mov $228,%eax
    mov $1,%edi
    lea after(%rip),%rsi
    syscall
    test %rax,%rax
    jne fail
    mov after(%rip),%rax
    sub before(%rip),%rax
    imul $1000000000,%rax,%rax
    add after+8(%rip),%rax
    sub before+8(%rip),%rax
    cmp $2000000,%rax
    jb fail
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
.balign 8
delay:.quad 0,2000000
ok:.ascii "TIMED_SLEEP_OK\n"
ok_end:
bad:.ascii "TIMED_SLEEP_FAIL\n"
bad_end:
.section .bss
.balign 8
before:.skip 16
after:.skip 16
done:.skip 4
.balign 16
stack:.skip 8192
stack_end:
.section .note.GNU-stack,"",@progbits
