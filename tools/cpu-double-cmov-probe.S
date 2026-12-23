/* SPDX-License-Identifier: GPL-2.0-only */
/* Exact integer CMOV16 register/memory semantics and guest x87 binary64
 * load/store, preserving the stack and respecting the RC control word. */
.section .text
.global _start
_start:
    movabs $0x1122334455667788,%rcx
    movabs $0x887766554433abcd,%rax
    cmp $0,%eax
    cmovae %ax,%cx
    movabs $0x112233445566abcd,%rdx
    cmp %rdx,%rcx
    jne fail
    movabs $0x8877665544332211,%r9
    xor %eax,%eax
    cmovz word_value(%rip),%r9w
    movabs $0x8877665544335a3c,%rdx
    cmp %rdx,%r9
    jne fail
    /* A false condition leaves all destination bits alone. */
    xor %eax,%eax
    cmovnz word_value(%rip),%r9w
    cmp %rdx,%r9
    jne fail
    xor %r12d,%r12d
roundtrip:
    lea values(%rip),%r13
    fldl (%r13,%r12,8)
    fstl output(%rip)
    mov output(%rip),%rax
    cmp (%r13,%r12,8),%rax
    jne fail
    fstpl output(%rip)
    mov output(%rip),%rax
    cmp (%r13,%r12,8),%rax
    jne fail
    inc %r12d
    cmp $9,%r12d
    jb roundtrip
    /* Exact halfway extended value: nearest-even then upward. */
    fldcw nearest(%rip)
    fldt halfway(%rip)
    fstpl output(%rip)
    movabs $0x3ff0000000000000,%rdx
    cmp %rdx,output(%rip)
    jne fail
    fldcw upward(%rip)
    fldt halfway(%rip)
    fstpl output(%rip)
    movabs $0x3ff0000000000001,%rdx
    cmp %rdx,output(%rip)
    jne fail
    fldcw nearest(%rip)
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
values:.quad 0,0x8000000000000000,0x3ff8000000000000,0xc004000000000000
       .quad 1,0x000fffffffffffff,0x0010000000000000,0x7fefffffffffffff,0x7ff0000000000000
halfway:.quad 0x8000000000000400
        .short 0x3fff
word_value:.short 0x5a3c
nearest:.short 0x037f
upward:.short 0x0b7f
ok:.ascii "CPU_DOUBLE_CMOV_OK\n"
ok_end:
bad:.ascii "CPU_DOUBLE_CMOV_FAIL\n"
bad_end:
.section .bss
.balign 8
output:.skip 8
.section .note.GNU-stack,"",@progbits
