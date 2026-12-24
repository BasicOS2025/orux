/* SPDX-License-Identifier: GPL-2.0-only */
/* A dword beginning three bytes before a 64 KiB backing boundary
 * straddles independently committed high guest memory. Sign extension
 * must not require physically contiguous storage. */
.section .text
.global _start
_start:
    mov $9,%eax
    movabs $0x400000000,%rdi
    mov $131072,%esi
    xor %edx,%edx
    mov $0x22,%r10d
    mov $-1,%r8
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r12
    mov $10,%eax
    mov %r12,%rdi
    mov $65536,%esi
    mov $3,%edx
    syscall
    test %rax,%rax
    jne fail
    /* Commit a separate spacer so the adjacent VA chunks cannot be
       accidentally contiguous in physical backing. */
    mov $9,%eax
    movabs $0x500000000,%rdi
    mov $65536,%esi
    xor %edx,%edx
    mov $0x22,%r10d
    mov $-1,%r8
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%rdi
    mov $10,%eax
    mov $65536,%esi
    mov $3,%edx
    syscall
    test %rax,%rax
    jne fail
    mov $10,%eax
    lea 65536(%r12),%rdi
    mov $65536,%esi
    mov $3,%edx
    syscall
    test %rax,%rax
    jne fail
    movb $0x67,65533(%r12)
    movb $0x45,65534(%r12)
    movb $0x23,65535(%r12)
    movb $0x81,65536(%r12)
    movslq 65533(%r12),%rax
    movabs $0xffffffff81234567,%rdx
    cmp %rdx,%rax
    jne fail
    movb $0x12,65536(%r12)
    movslq 65533(%r12),%rax
    cmp $0x12234567,%rax
    jne fail
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    xor %edi,%edi
    jmp finish
fail:
    mov $1,%eax
    mov $1,%edi
    lea bad(%rip),%rsi
    mov $bad_end-bad,%edx
    syscall
    mov $1,%edi
finish:
    mov $231,%eax
    syscall
.section .rodata
ok:.ascii "MOVSXD_CROSS_BACKING_OK\n"
ok_end:
bad:.ascii "MOVSXD_CROSS_BACKING_FAIL\n"
bad_end:
.section .note.GNU-stack,"",@progbits
