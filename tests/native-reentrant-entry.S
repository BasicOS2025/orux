/* SPDX-License-Identifier: GPL-2.0-only */
/* Standalone fixture kernel; no production path. */
.section .text
.global ring3_enter,ring3_syscall,ring3_page_fault,ring3_return
ring3_enter:
    push %rbp
    push %rbx
    push %r12
    push %r13
    push %r14
    push %r15
    mov %rsp,saved_kernel_rsp(%rip)
    pushq $0x1b
    push %rsi
    pushq $2
    pushq $0x23
    push %rdi
    /* Linux process entry has no dynamic loader finalizer for static ELF. */
    xor %eax,%eax
    xor %ebx,%ebx
    xor %ecx,%ecx
    xor %edx,%edx
    xor %esi,%esi
    xor %edi,%edi
    xor %ebp,%ebp
    xor %r8d,%r8d
    xor %r9d,%r9d
    xor %r10d,%r10d
    xor %r11d,%r11d
    xor %r12d,%r12d
    xor %r13d,%r13d
    xor %r14d,%r14d
    xor %r15d,%r15d
    iretq
ring3_return:
    mov %rdi,%rax
    mov saved_kernel_rsp(%rip),%rsp
    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %rbx
    pop %rbp
    ret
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
saved_kernel_rsp:.skip 8
.balign 16
syscall_stack:.skip 32768
syscall_stack_top:
.section .note.GNU-stack,"",@progbits
