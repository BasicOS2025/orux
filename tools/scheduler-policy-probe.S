/* SPDX-License-Identifier: GPL-2.0-only */
.section .text
.global _start
_start:
    xor %edi,%edi
    mov $145,%eax
    syscall
    test %rax,%rax
    jne fail
    movl $99,param(%rip)
    xor %edi,%edi
    lea param(%rip),%rsi
    mov $143,%eax
    syscall
    test %rax,%rax
    jne fail
    cmpl $0,param(%rip)
    jne fail
    mov $146,%eax
    xor %edi,%edi
    syscall
    test %rax,%rax
    jne fail
    mov $147,%eax
    mov $1,%edi
    syscall
    cmp $1,%rax
    jne fail
    mov $140,%eax
    xor %edi,%edi
    xor %esi,%esi
    syscall
    cmp $20,%rax
    jne fail
    mov $141,%eax
    xor %edi,%edi
    xor %esi,%esi
    xor %edx,%edx
    syscall
    test %rax,%rax
    jne fail
    mov $204,%eax
    xor %edi,%edi
    mov $8,%esi
    lea mask(%rip),%rdx
    syscall
    cmp $8,%rax
    jne fail
    cmpq $1,mask(%rip)
    jne fail
    mov $145,%eax
    mov $2147483646,%edi
    syscall
    cmp $-3,%rax
    jne fail
    mov $1,%eax
    mov $1,%edi
    lea success(%rip),%rsi
    mov $success_end-success,%edx
    syscall
    xor %edi,%edi
    jmp finish
fail:
    mov $1,%edi
finish:
    mov $231,%eax
    syscall
.section .rodata
success:.ascii "SCHEDULER_POLICY_OK\n"
success_end:
.section .bss
.balign 8
mask:.quad 0
param:.long 0
.section .note.GNU-stack,"",@progbits
