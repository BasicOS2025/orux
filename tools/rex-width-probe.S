/* SPDX-License-Identifier: GPL-2.0-only */
/* REX.W overrides redundant 66 for integer instructions. The mandatory
 * SIMD 66 prefix and ordinary 16-bit MOV remain semantically distinct. */
.section .text
.global _start
_start:
    lea input(%rip),%rdi
    /* Actual Chrome's bytes: data16 mov rbx,[rdi]. */
    .byte 0x66,0x48,0x8b,0x1f
    movabs $0x8877665544332211,%rax
    cmp %rax,%rbx
    jne fail
    lea output(%rip),%rdi
    .byte 0x66,0x48,0x89,0x1f
    cmp %rax,(%rdi)
    jne fail
    /* Repeated 66, REX.W with extended register and RIP-relative address. */
    .byte 0x66,0x66,0x4c,0x8b,0x0d
    .long input - . - 4
    cmp %rax,%r9
    jne fail
    /* Arithmetic and immediate-width semantics. */
    .byte 0x66,0x49,0x83,0xc1,0x01
    movabs $0x8877665544332212,%rax
    cmp %rax,%r9
    jne fail
    .byte 0x66,0x49,0xc7,0xc0,0xff,0xff,0xff,0xff
    cmp $-1,%r8
    jne fail
    /* CMOV with REX.W copies all 64 bits. */
    xor %eax,%eax
    .byte 0x66,0x4d,0x0f,0x44,0xc1
    cmp %r8,%r9
    jne fail
    /* A mandatory 66 prefix still makes MOVQ target an XMM register. */
    movq %r9,%xmm0
    movq %xmm0,%rdx
    cmp %r9,%rdx
    jne fail
    /* Without REX.W, ordinary 16-bit MOV preserves the upper bits. */
    movabs $0x1122334455667788,%rbx
    lea input(%rip),%rdi
    .byte 0x66,0x8b,0x1f
    movabs $0x1122334455662211,%rax
    cmp %rax,%rbx
    jne fail
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    xor %edi,%edi
    mov $60,%eax
    syscall
fail:
    mov $1,%eax
    mov $1,%edi
    lea bad(%rip),%rsi
    mov $bad_end-bad,%edx
    syscall
    mov $1,%edi
    mov $60,%eax
    syscall
.section .rodata
.balign 8
input:.quad 0x8877665544332211
ok:.ascii "REX_WIDTH_OK\n"
ok_end:
bad:.ascii "REX_WIDTH_FAIL\n"
bad_end:
.section .bss
.balign 8
output:.skip 8
.section .note.GNU-stack,"",@progbits
