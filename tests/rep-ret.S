/* SPDX-License-Identifier: GPL-2.0-only */
.section .text
.global _start
_start:
    mov %rsp,%r12
    mov $0x12345678,%eax
    mov $0x23456789,%ecx
    call hint_return
    cmp %r12,%rsp
    jne failure
    cmp $0x12345678,%eax
    jne failure
    cmp $0x23456789,%ecx
    jne failure
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    xor %edi,%edi
    jmp done
failure:
    mov $1,%edi
done:
    mov $60,%eax
    syscall
hint_return:
    .byte 0xf3,0xc3
.section .rodata
ok:.ascii "REP_RET_OK\n"
ok_end:
.section .note.GNU-stack,"",@progbits
