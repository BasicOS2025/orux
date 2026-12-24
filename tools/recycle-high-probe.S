/* SPDX-License-Identifier: GPL-2.0-only */
/* Repeated anonymous high reserve/commit/discard/unmap must reuse real
 * private memory and preserve zero-fill semantics. 128 x 32 MiB exceeds
 * the initial contiguous arena of the test VM. */
.section .text
.global _start
_start:
    xor %r13d,%r13d
next:
    mov $9,%eax
    movabs $0x100000000,%rdi
    mov $33554432,%esi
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
    mov $33554432,%esi
    mov $3,%edx
    syscall
    test %rax,%rax
    jne fail
    cmpb $0,(%r12)
    jne fail
    cmpb $0,33554431(%r12)
    jne fail
    movb $0xa5,(%r12)
    movb $0x5a,33554431(%r12)
    mov $28,%eax
    mov %r12,%rdi
    mov $33554432,%esi
    mov $4,%edx
    syscall
    test %rax,%rax
    jne fail
    cmpb $0,(%r12)
    jne fail
    cmpb $0,33554431(%r12)
    jne fail
    movb $0x27,(%r12)
    mov $11,%eax
    mov %r12,%rdi
    mov $33554432,%esi
    syscall
    test %rax,%rax
    jne fail
    inc %r13d
    cmp $128,%r13d
    jb next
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
ok:.ascii "RECYCLE_HIGH_OK\n"
ok_end:
bad:.ascii "RECYCLE_HIGH_FAIL\n"
bad_end:
.section .note.GNU-stack,"",@progbits
