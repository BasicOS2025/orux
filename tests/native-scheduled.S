/* SPDX-License-Identifier: GPL-2.0-only */
/* Standalone scheduled fixture kernel, not production. */
.section .text
.global native_sched_enter,native_sched_irq,ring3_syscall,ring3_page_fault
native_sched_enter:
    mov %rdi,%rsp
    jmp restore
native_sched_irq:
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
    call native_sched_tick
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
ring3_syscall:
    cld
    mov %rsp,saved_user_rsp(%rip)
    lea syscall_stack_top(%rip),%rsp
    push %r11
    push %rcx
    push %rdi
    push %rsi
    push %rdx
    push %r8
    push %r9
    push %r10
    pushq $0
    push %r9
    mov %r8,%r9
    mov %r10,%r8
    mov %rdx,%rcx
    mov %rsi,%rdx
    mov %rdi,%rsi
    mov %rax,%rdi
    call linux_dispatch
    add $16,%rsp
    pop %r10
    pop %r9
    pop %r8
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
ring3_page_fault:
    cld
    mov %rsp,%rdi
    call linux_fault
    add $8,%rsp
    iretq
.section .bss
.balign 16
saved_user_rsp:.skip 8
.balign 16
syscall_stack:.skip 32768
syscall_stack_top:
.section .note.GNU-stack,"",@progbits
