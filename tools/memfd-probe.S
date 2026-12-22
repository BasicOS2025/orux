/* SPDX-License-Identifier: GPL-2.0-only */
/* Dynamic ELF with actual Linux loader; reproduce Chrome shared memfd I/O. */
.section .text
.global _start
_start:
    mov $2,%eax
    lea null(%rip),%rdi
    xor %esi,%esi
    xor %edx,%edx
    syscall
    cmp $3,%rax
    jne fail
    mov $319,%eax
    lea name(%rip),%rdi
    mov $11,%esi
    syscall
    cmp $4,%rax
    jne fail
    mov $77,%eax
    mov $4,%edi
    mov $0x10020,%esi
    syscall
    test %rax,%rax
    jne fail
    mov $18,%eax
    mov $4,%edi
    lea data(%rip),%rsi
    mov $4,%edx
    xor %r10d,%r10d
    syscall
    cmp $4,%rax
    jne fail
    mov $72,%eax
    mov $4,%edi
    mov $1033,%esi
    mov $7,%edx
    syscall
    test %rax,%rax
    jne fail
    mov $257,%eax
    mov $-100,%edi
    lea proc(%rip),%rsi
    mov $0x80000,%edx
    xor %r10d,%r10d
    syscall
    cmp $5,%rax
    jne fail
    mov $9,%eax
    xor %edi,%edi
    mov $0x10020,%esi
    mov $3,%edx
    mov $1,%r10d
    movabs $0x0000000500000004,%r8
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    mov (%rax),%eax
    cmp $0x5845524f,%eax
    jne fail
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    xor %edi,%edi
    jmp exit
fail:
    mov $1,%eax
    mov $1,%edi
    lea bad(%rip),%rsi
    mov $bad_end-bad,%edx
    syscall
    mov $1,%edi
exit:
    mov $60,%eax
    syscall
.section .rodata
null:.asciz "/dev/null"
proc:.asciz "/proc/self/fd/4"
name:.asciz "orux-shared"
data:.long 0x5845524f
ok:.ascii "MEMFD_MMAP_OK\n"
ok_end:
bad:.ascii "MEMFD_MMAP_FAIL\n"
bad_end:
.section .note.GNU-stack,"",@progbits
