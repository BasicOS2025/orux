/* SPDX-License-Identifier: GPL-2.0-only */
/* Guest FPREM/FNSTSW AX loop matching the Chrome failure. */
.section .text
.global _start
_start:
    fldl five(%rip)
    fldl seventeen(%rip)
    fprem
    movabs $0x1122334455660000,%rax
    fnstsw %ax
    mov %rax,%rcx
    shr $16,%rcx
    movabs $0x112233445566,%rdx
    cmp %rdx,%rcx
    jne fail
    and $0x4700,%eax
    cmp $0x4200,%eax
    jne fail
    fstpl output(%rip)
    fstp %st(0)
    mov two(%rip),%rax
    cmp %rax,output(%rip)
    jne fail
    fldl five(%rip)
    fldl eighteen(%rip)
    fprem1
    fnstsw %ax
    and $0x4700,%eax
    cmp $0x0100,%eax
    jne fail
    fstpl output(%rip)
    fstp %st(0)
    mov minus_two(%rip),%rax
    cmp %rax,output(%rip)
    jne fail
    fldl three(%rip)
    fldl huge(%rip)
    xor %ecx,%ecx
again:
    fprem
    fnstsw %ax
    inc %ecx
    cmp $20,%ecx
    jae fail
    test $0x0400,%eax
    jnz again
    cmp $1,%ecx
    jbe fail
    fstpl output(%rip)
    fstp %st(0)
    mov one(%rip),%rax
    cmp %rax,output(%rip)
    jne fail
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    xor %ebx,%ebx
    jmp done
fail:
    lea bad(%rip),%rsi
    mov $bad_end-bad,%edx
    mov $1,%ebx
done:
    mov $1,%eax
    mov $1,%edi
    syscall
    mov %ebx,%edi
    mov $60,%eax
    syscall
.section .rodata
.balign 8
one:.double 1.0
two:.double 2.0
minus_two:.double -2.0
three:.double 3.0
five:.double 5.0
seventeen:.double 17.0
eighteen:.double 18.0
huge:.quad 0x52b0000000000000
ok:.ascii "X87_REMAINDER_OK\n"
ok_end:
bad:.ascii "X87_REMAINDER_FAIL\n"
bad_end:
.section .bss
.balign 8
output:.skip 8
.section .note.GNU-stack,"",@progbits
