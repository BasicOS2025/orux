/* SPDX-License-Identifier: GPL-2.0-only */
/* Actual guest x87 memory/register arithmetic and comparisons, including
 * the exact DC 44 24 F0 FADD m64 encoding observed in Chrome. */
.section .text
.global _start
_start:
    mov two(%rip),%rax
    mov %rax,-16(%rsp)
    fldl six(%rip)
    faddl -16(%rsp)
    fstl output(%rip)
    mov eight(%rip),%rax
    cmp %rax,output(%rip)
    jne fail
    fmull two(%rip)
    fsubl two(%rip)
    fdivl two(%rip)
    fsubrl ten(%rip)
    fdivrl six(%rip)
    fstpl output(%rip)
    mov two(%rip),%rax
    cmp %rax,output(%rip)
    jne fail
    /* Float32 and signed integer16 memory operands. */
    fldl six(%rip)
    fadds single_two(%rip)
    fmuls single_two(%rip)
    fisubs int_two(%rip)
    fstpl output(%rip)
    mov fourteen(%rip),%rax
    cmp %rax,output(%rip)
    jne fail
    /* Register arithmetic with and without pop. */
    fldl six(%rip)
    fldl two(%rip)
    .byte 0xde,0xc1   /* FADDP ST(1),ST(0) */
    fstpl output(%rip)
    mov eight(%rip),%rax
    cmp %rax,output(%rip)
    jne fail
    fldl six(%rip)
    fldl two(%rip)
    .byte 0xde,0xe9   /* FSUBP ST(1),ST(0) */
    fstpl output(%rip)
    mov four(%rip),%rax
    cmp %rax,output(%rip)
    jne fail
    fldl six(%rip)
    fldl two(%rip)
    .byte 0xdc,0xe9   /* FSUB ST(1),ST(0) */
    fstp %st(0)
    fstpl output(%rip)
    mov four(%rip),%rax
    cmp %rax,output(%rip)
    jne fail
    /* Compare m64 sets C0 for less-than; status saved through FNSTENV. */
    fldl two(%rip)
    fcoml six(%rip)
    fnstenv environment(%rip)
    movzwl environment+4(%rip),%eax
    and $0x4500,%eax
    cmp $0x0100,%eax
    jne fail
    fstp %st(0)
    /* The real Chrome pattern includes FUCOMIP followed by FSTP. */
    fldl two(%rip)
    fldl six(%rip)
    fucomip %st(1),%st
    fstp %st(0)
    jbe fail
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
two:.double 2.0
four:.double 4.0
six:.double 6.0
eight:.double 8.0
ten:.double 10.0
fourteen:.double 14.0
single_two:.float 2.0
int_two:.short 2
ok:.ascii "X87_GUEST_ARITH_OK\n"
ok_end:
bad:.ascii "X87_GUEST_ARITH_FAIL\n"
bad_end:
.section .bss
.balign 8
output:.skip 8
environment:.skip 28
.section .note.GNU-stack,"",@progbits
