/* SPDX-License-Identifier: GPL-2.0-only */
/* Test-only fixed timer IRQ entry and native user loops. */
.section .text
.global native_preempt_enter,native_preempt_irq
native_preempt_enter:
    mov %rdi,%rsp
    jmp restore
native_preempt_irq:
    cld
    push %rax
    push %rbx
    push %rcx
    push %rdx
    push %rbp
    push %rsi
    push %rdi
    push %r8
    push %r9
    push %r10
    push %r11
    push %r12
    push %r13
    push %r14
    push %r15
    mov %rsp,%rdi
    call native_preempt_tick
restore:
    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %r11
    pop %r10
    pop %r9
    pop %r8
    pop %rdi
    pop %rsi
    pop %rbp
    pop %rdx
    pop %rcx
    pop %rbx
    pop %rax
    iretq
.section .rodata
.global native_preempt_user_start,native_preempt_user_end
native_preempt_user_start:
    mov $0x40002000,%edi
    mov (%rdi),%r12
    movq %r12,%xmm0
    push %r12
loop:
    cmp (%rsp),%r12
    jne bad
    movq %xmm0,%rax
    cmp %r12,%rax
    jne bad
    mov %fs:0,%rax
    cmp %r12,%rax
    jne bad
    cmp (%rdi),%r12
    jne bad
    incq 8(%rdi)
    jmp loop
bad:
    movq $1,16(%rdi)
    jmp bad
native_preempt_user_end:
.section .note.GNU-stack,"",@progbits
