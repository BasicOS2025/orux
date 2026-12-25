/* SPDX-License-Identifier: GPL-2.0-only */
/* Test-only fixed timer IRQ entry and native user loops. */
.section .text
.global native_preempt_enter,native_preempt_irq,native_preempt_syscall,native_preempt_pf
native_preempt_enter:
    mov %rdi,%rsp
    jmp restore
.macro save_regs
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
.endm
native_preempt_irq:
    cld
    save_regs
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
native_preempt_pf:
    cld
    save_regs
    mov %rsp,%rdi
    sub $8,%rsp
    call native_preempt_fault
    mov %rax,%rsp
    jmp restore
native_preempt_syscall:
    cld
    mov %rsp,saved_user_rsp(%rip)
    lea syscall_stack_top(%rip),%rsp
    push %r11
    push %rcx
    push %rdi
    push %rsi
    push %rdx
    push %r10
    push %r8
    push %r9
    mov %rdx,%rcx
    mov %rsi,%rdx
    mov %rdi,%rsi
    mov %rax,%rdi
    call native_preempt_dispatch
    pop %r9
    pop %r8
    pop %r10
    pop %rdx
    pop %rsi
    pop %rdi
    pop %rcx
    pop %r11
    pushq $0x1b
    pushq saved_user_rsp(%rip)
    push %r11
    pushq $0x23
    push %rcx
    iretq
.section .rodata
.global native_preempt_user_start,native_preempt_user_end
native_preempt_user_start:
    mov $0x40002000,%edi
    mov (%rdi),%r12
    movq %r12,%xmm0
    push %r12
    mov $1,%eax
    mov $1,%edi
    mov $0x40002100,%esi
    mov $26,%edx
    syscall
    cmp $26,%rax
    jne bad_reload
    mov $1,%eax
    mov $1,%edi
    mov $0x100000,%esi
    mov $1,%edx
    syscall
    cmp $-14,%rax
    jne bad_reload
    mov $0x40002000,%edi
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
    testq $4095,8(%rdi)
    jne fault_check
    mov $39,%eax
    syscall
    cmp 24(%rdi),%rax
    jne bad
fault_check:
    cmpq $0,40(%rdi)
    je loop
    cmpq $4,32(%rdi)
    jb loop
    mov $0x100000,%eax
    mov (%rax),%rax
bad_reload:
    mov $0x40002000,%edi
bad:
    movq $1,16(%rdi)
    jmp bad
native_preempt_user_end:
.section .bss
.balign 16
saved_user_rsp:.skip 8
.balign 16
syscall_stack:.skip 16384
syscall_stack_top:
.section .note.GNU-stack,"",@progbits
