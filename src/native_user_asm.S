/* SPDX-License-Identifier: GPL-2.0-only */
/* Fixed diagnostic user blobs and privilege transition. Never used for arbitrary ELF. */
.section .text
.global native_probe_enter,native_probe_return,native_probe_syscall_entry
.global native_probe_pf_entry,native_probe_gp_entry,native_probe_ud_entry
.global native_watch_irq_entry,native_watch_spurious_entry,native_watch_drain_pending,native_pair_resume
native_probe_enter:
    push %rbp
    push %rbx
    push %r12
    push %r13
    push %r14
    push %r15
    mov %rsp,saved_kernel_rsp(%rip)
    pushq $0x1b
    push %rsi
    push %rdx
    pushq $0x23
    push %rdi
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
native_probe_return:
    /* Long-mode ring-3 exceptions/IRQs can enter with null SS. Restore
       the known kernel data selectors before returning to the shell. */
    mov $0x10,%ax
    mov %ax,%ss
    mov %ax,%ds
    mov %ax,%es
    mov %rdi,%rax
    mov saved_kernel_rsp(%rip),%rsp
    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %rbx
    pop %rbp
    ret
native_probe_syscall_entry:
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
    call native_probe_dispatch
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
native_watch_irq_entry:
    testb $3,8(%rsp)
    jz watchdog_kernel_irq
    cmpb $0,native_pair_active(%rip)
    jne native_pair_irq
    pushq $0
    mov $0xf0,%esi
    jmp fault
watchdog_kernel_irq:
    /* Only a pending timer drained during supervisor cleanup. */
    push %rax
    mov native_watch_apic(%rip),%rax
    movl $0,0xb0(%rax)
    pop %rax
    iretq
native_pair_irq:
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
    call native_pair_tick
    jmp pair_restore
native_pair_resume:
    mov %rdi,%rsp
pair_restore:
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
native_watch_spurious_entry:
    iretq
native_watch_drain_pending:
    sti
    nop
    cli
    ret
native_probe_pf_entry:
    mov $14,%esi
    jmp fault
native_probe_gp_entry:
    mov $13,%esi
    jmp fault
native_probe_ud_entry:
    pushq $0
    mov $6,%esi
fault:
    cld
    mov %rsp,%rdi
    call native_probe_fault
    ud2
.section .rodata
.global native_probe_good_start,native_probe_good_end,native_probe_bad_start,native_probe_bad_end
native_probe_good_start:
    movabs $0x4000002000,%rdi
    mov $29,%esi
    mov $1,%eax
    syscall
    cmp $29,%rax
    jne bad_exit
    mov $60,%eax
    xor %edi,%edi
    syscall
bad_exit:
    mov $60,%eax
    mov $1,%edi
    syscall
    ud2
native_probe_good_end:
native_probe_bad_start:
    mov $0x100000,%eax
    movb (%rax),%al
    mov $60,%eax
    xor %edi,%edi
    syscall
    ud2
native_probe_bad_end:
.global native_probe_write_start,native_probe_write_end,native_probe_nx_start,native_probe_nx_end,native_probe_io_start,native_probe_io_end
native_probe_write_start:
    movabs $0x4000000000,%rax
    movb $0,(%rax)
    mov $60,%eax
    xor %edi,%edi
    syscall
    ud2
native_probe_write_end:
native_probe_nx_start:
    movabs $0x4000002000,%rax
    call *%rax
    mov $60,%eax
    xor %edi,%edi
    syscall
    ud2
native_probe_nx_end:
native_probe_io_start:
    mov $0x80,%edx
    xor %eax,%eax
    outb %al,%dx
    mov $60,%eax
    xor %edi,%edi
    syscall
    ud2
native_probe_io_end:
/* Fixed ring-3 test, not a user-supplied executable. */
.global native_huge_start,native_huge_end,native_huge_write_fault_start,native_huge_write_fault_end
.global native_huge_read_fault_start,native_huge_read_fault_end
native_huge_start:
    mov $9,%eax
    xor %edi,%edi
    mov $0x200000,%esi
    mov $3,%edx
    mov $2,%r10d
    mov $3,%r8
    xor %r9d,%r9d
    syscall
    movabs $0x4010000000,%rbx
    cmp %rbx,%rax
    jne native_huge_bad
    cmpb $0x1a,(%rbx)
    jne native_huge_bad
    cmpb $0x3c,0x1fffff(%rbx)
    jne native_huge_bad
    /* Whole-file permission changes must not split the 2 MiB leaf. */
    mov $10,%eax
    mov %rbx,%rdi
    mov $0x200000,%esi
    mov $1,%edx
    syscall
    test %rax,%rax
    jne native_huge_bad
    mov $10,%eax
    mov %rbx,%rdi
    mov $0x200000,%esi
    mov $3,%edx
    syscall
    test %rax,%rax
    jne native_huge_bad
    movb $0x6a,(%rbx)
    movb $0x4b,0x1000(%rbx)
    movb $0x7b,0x1fffff(%rbx)
    mov $10,%eax
    lea 0x1000(%rbx),%rdi
    mov $4096,%esi
    mov $1,%edx
    syscall
    test %rax,%rax
    jne native_huge_bad
    cmpb $0x4b,0x1000(%rbx)
    jne native_huge_bad
    mov $11,%eax
    lea 0x2000(%rbx),%rdi
    mov $4096,%esi
    syscall
    test %rax,%rax
    jne native_huge_bad
    cmpb $0x6a,(%rbx)
    jne native_huge_bad
    cmpb $0x7b,0x1fffff(%rbx)
    jne native_huge_bad
    mov $9,%eax
    xor %edi,%edi
    mov $4096,%esi
    mov $1,%edx
    mov $2,%r10d
    mov $4,%r8
    xor %r9d,%r9d
    syscall
    lea 0x200000(%rbx),%rdi
    cmp %rax,%rdi
    jne native_huge_bad
    cmpb $0x5c,(%rax)
    jne native_huge_bad
    mov $60,%eax
    xor %edi,%edi
    syscall
native_huge_bad:
    mov $60,%eax
    mov $1,%edi
    syscall
    ud2
native_huge_end:
native_huge_write_fault_start:
    movabs $0x4010001000,%rax
    movb $0xff,(%rax)
    mov $60,%eax
    xor %edi,%edi
    syscall
    ud2
native_huge_write_fault_end:
native_huge_read_fault_start:
    movabs $0x4010002000,%rax
    movb (%rax),%al
    mov $60,%eax
    xor %edi,%edi
    syscall
    ud2
native_huge_read_fault_end:
.global native_watch_loop_start,native_watch_loop_end
native_watch_loop_start:
    jmp native_watch_loop_start
native_watch_loop_end:
.global native_watch_pending_start,native_watch_pending_end
native_watch_pending_start:
    mov $4096,%eax
    syscall
    ud2
native_watch_pending_end:
.section .bss
.balign 16
saved_kernel_rsp:.skip 8
saved_user_rsp:.skip 8
.balign 16
syscall_stack:.skip 16384
syscall_stack_top:
.section .note.GNU-stack,"",@progbits
