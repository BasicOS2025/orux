/* SPDX-License-Identifier: GPL-2.0-only */
/* Unaligned SSE MOVQ across separately committed virtual chunks. */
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
    movb $0x11,65532(%r12)
    movb $0x22,65533(%r12)
    movb $0x33,65534(%r12)
    movb $0x44,65535(%r12)
    movb $0x55,65536(%r12)
    movb $0x66,65537(%r12)
    movb $0x77,65538(%r12)
    movb $0x88,65539(%r12)
    pcmpeqb %xmm1,%xmm1
    /* Use F3 + REX.X/B + 0F 7E, just like the Chrome load. */
    mov $65536,%r15d
    movq -4(%r12,%r15,1),%xmm1
    movq %xmm1,%rax
    movabs $0x8877665544332211,%rdx
    cmp %rdx,%rax
    jne fail
    psrldq $8,%xmm1
    movq %xmm1,%rax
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
ok:.ascii "MOVQ_CROSS_BACKING_OK\n"
ok_end:
bad:.ascii "MOVQ_CROSS_BACKING_FAIL\n"
bad_end:
.section .note.GNU-stack,"",@progbits
