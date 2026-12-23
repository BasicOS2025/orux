/* SPDX-License-Identifier: GPL-2.0-only */
/* Real non-REP string instructions, including Qt's bare 66 A5. */
.section .text
.global _start
_start:
    cld
    lea src(%rip),%rsi
    lea dst(%rip),%rdi
    mov $0x12345678,%ecx
    movsb
    movsw
    movsl
    movsq
    cmp $0x12345678,%ecx
    jne fail
    lea src+15(%rip),%rax
    cmp %rax,%rsi
    jne fail
    lea dst+15(%rip),%rax
    cmp %rax,%rdi
    jne fail
    movq src(%rip),%rax
    cmpq %rax,dst(%rip)
    jne fail
    movl src+8(%rip),%eax
    cmpl %eax,dst+8(%rip)
    jne fail
    movw src+12(%rip),%ax
    cmpw %ax,dst+12(%rip)
    jne fail
    movb src+14(%rip),%al
    cmpb %al,dst+14(%rip)
    jne fail
    lea src+12(%rip),%rsi
    lea dst+16(%rip),%rdi
    std
    movsw
    lea src+10(%rip),%rax
    cmp %rax,%rsi
    jne fail
    lea dst+14(%rip),%rax
    cmp %rax,%rdi
    jne fail
    movw src+12(%rip),%ax
    cmpw %ax,dst+16(%rip)
    jne fail
    cld
    movabs $0x1122334455667788,%rax
    lea src+2(%rip),%rsi
    lodsw
    movabs $0x1122334455660403,%rbx
    cmp %rbx,%rax
    jne fail
    lea dst+18(%rip),%rdi
    stosw
    cmpw $0x0403,dst+18(%rip)
    jne fail
    lea src+2(%rip),%rsi
    lea dst+18(%rip),%rdi
    cmpsw
    jne fail
    lea dst+18(%rip),%rdi
    scasw
    jne fail
    movabs $0x1122334455660003,%rdx
    imulw $0x8ca0,%dx,%dx
    jno fail
    movabs $0x112233445566a5e0,%rax
    cmp %rdx,%rax
    jne fail
    movabs $0x112233445566fff9,%rdx
    imulw $-3,%dx,%dx
    jo fail
    movabs $0x1122334455660015,%rax
    cmp %rdx,%rax
    jne fail
    imulw $2,src(%rip),%dx
    jo fail
    movabs $0x1122334455660402,%rax
    cmp %rdx,%rax
    jne fail
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    xor %edi,%edi
    jmp end
fail:
    cld
    mov $1,%eax
    mov $1,%edi
    lea bad(%rip),%rsi
    mov $bad_end-bad,%edx
    syscall
    mov $1,%edi
end:
    mov $231,%eax
    syscall
.section .rodata
src:.byte 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16
ok:.ascii "X86_STRING_SINGLE_OK\n"
ok_end:
bad:.ascii "X86_STRING_SINGLE_FAIL\n"
bad_end:
.section .bss
.align 16
dst:.space 32
