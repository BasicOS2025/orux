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
    /* Existing regular file: readlink must be EINVAL, including readlinkat with
       a zero-extended negative AT_FDCWD. Qt canonicalizes plugin paths this way. */
    mov $89,%eax
    lea loader(%rip),%rdi
    lea scratch(%rip),%rsi
    mov $64,%edx
    syscall
    cmp $-22,%rax
    jne fail
    mov $267,%eax
    mov $-100,%edi
    lea relative_loader(%rip),%rsi
    lea scratch(%rip),%rdx
    mov $64,%r10d
    syscall
    cmp $-22,%rax
    jne fail
    /* Futex wake-op atomic ADD(1), compare old word == 5. */
    mov $5,futex2(%rip)
    mov $202,%eax
    lea futex1(%rip),%rdi
    mov $133,%esi
    mov $1,%edx
    mov $1,%r10d
    lea futex2(%rip),%r8
    mov $0x10001005,%r9d
    syscall
    test %rax,%rax
    jne fail
    cmpl $6,futex2(%rip)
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
loader:.asciz "/lib64/ld-linux-x86-64.so.2"
relative_loader:.asciz "lib64/ld-linux-x86-64.so.2"
data:.long 0x5845524f
ok:.ascii "MEMFD_MMAP_OK\n"
ok_end:
bad:.ascii "MEMFD_MMAP_FAIL\n"
bad_end:
.section .bss
scratch:.skip 64
.balign 4
futex1:.skip 4
futex2:.skip 4
.section .note.GNU-stack,"",@progbits
