/* SPDX-License-Identifier: GPL-2.0-only */
/* Immutable shared file data stays non-writable and reclaimable. */
.section .text
.global _start
_start:
    mov $257,%eax
    mov $-100,%edi
    lea path(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r14
    xor %r13d,%r13d
next:
    mov $9,%eax
    xor %edi,%edi
    mov $1048576,%esi
    mov $1,%edx
    mov $1,%r10d
    mov %r14,%r8
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r12
    movabs $0x100000000,%rbx
    cmp %rbx,%r12
    jb fail
    cmpl $0x464c457f,(%r12)
    jne fail
    cmpb $0x5a,524288(%r12)
    jne fail
    mov $10,%eax
    mov %r12,%rdi
    mov $1048576,%esi
    mov $3,%edx
    syscall
    cmp $-13,%rax
    jne fail
    mov $11,%eax
    mov %r12,%rdi
    mov $1048576,%esi
    syscall
    test %rax,%rax
    jne fail
    inc %r13d
    cmp $128,%r13d
    jb next
    /* Closing the descriptor must not invalidate the mapping. Split the
     * middle page, verify both live sides, then unmap across the hole. */
    mov $9,%eax
    xor %edi,%edi
    mov $12288,%esi
    mov $1,%edx
    mov $1,%r10d
    mov %r14,%r8
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r12
    mov $3,%eax
    mov %r14,%rdi
    syscall
    test %rax,%rax
    jne fail
    cmpl $0x464c457f,(%r12)
    jne fail
    mov $11,%eax
    lea 4096(%r12),%rdi
    mov $4096,%esi
    syscall
    test %rax,%rax
    jne fail
    cmpl $0x464c457f,(%r12)
    jne fail
    mov $10,%eax
    lea 4096(%r12),%rdi
    mov $4096,%esi
    mov $1,%edx
    syscall
    cmp $-12,%rax
    jne fail
    mov $11,%eax
    mov %r12,%rdi
    mov $12288,%esi
    syscall
    test %rax,%rax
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
path:.asciz "/apps/mmap-file-reuse-probe.elf"
ok:.ascii "MMAP_FILE_REUSE_OK\n"
ok_end:
bad:.ascii "MMAP_FILE_REUSE_FAIL\n"
bad_end:
.fill 1048576,1,0x5a
.section .note.GNU-stack,"",@progbits
