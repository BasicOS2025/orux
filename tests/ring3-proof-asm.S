/* SPDX-License-Identifier: GPL-2.0-only */
/* Test-only x86-64 user transition, no production ABI. */
#include "ring3-loop.inc"
.section .text
.global ring3_enter, ring3_syscall, ring3_page_fault
ring3_enter:
    pushq $0x1b
    push %rsi
    pushq $2
    pushq $0x23
    push %rdi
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
    mov %rdx,%rcx
    mov %rsi,%rdx
    mov %rdi,%rsi
    mov %rax,%rdi
    call ring3_dispatch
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
    call ring3_fault
    add $8,%rsp
    iretq
.section .rodata
.global ring3_user_start,ring3_user_end,ring3_after_read,ring3_after_supervisor_write,ring3_after_alias_read,ring3_after_write,ring3_after_execute
ring3_user_start:
    ring3_loop
    mov %rax,%rdi
    mov %r12d,%esi
    mov $4096,%eax
    syscall
    test %rax,%rax
    jne user_fail
    mov $0x40002040,%eax
    movzbl (%rax),%edi
    mov $4097,%eax
    syscall
    test %rax,%rax
    jne user_fail
    mov $0x40002040,%eax
    movb $0xa7,(%rax)
    mov $1,%eax
    mov $0x40002000,%edi
    mov $24,%esi
    syscall
    cmp $24,%rax
    jne user_fail
    mov $1,%eax
    mov $0x100000,%edi
    mov $1,%esi
    syscall
    cmp $-14,%rax
    jne user_fail
    mov $1,%eax
    mov $0x40002fff,%edi
    mov $2,%esi
    syscall
    cmp $-14,%rax
    jne user_fail
    mov $0x100000,%eax
    movb (%rax),%al
ring3_after_read:
    mov $0x100000,%eax
    movb $0,(%rax)
ring3_after_supervisor_write:
    mov $0x40002048,%eax
    mov (%rax),%rax
    movb (%rax),%al
ring3_after_alias_read:
    mov $0x40000000,%eax
    movb $0,(%rax)
ring3_after_write:
    mov $0x40002080,%eax
    call *%rax
ring3_after_execute:
    mov $60,%eax
    xor %edi,%edi
    syscall
user_fail:
    mov $60,%eax
    mov $1,%edi
    syscall
    ud2
ring3_user_end:
.section .bss
.balign 16
saved_user_rsp:.skip 8
.balign 16
syscall_stack:.skip 16384
syscall_stack_top:
.section .note.GNU-stack,"",@progbits
