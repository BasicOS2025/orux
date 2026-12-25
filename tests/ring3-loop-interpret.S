/* SPDX-License-Identifier: GPL-2.0-only */
#include "ring3-loop.inc"
.section .text
.global _start
_start:
    ring3_loop
    cmp $0x8702b3ce,%r12d
    jne fail
    mov %rax,%r13
    lea ticks(%rip),%rbx
    lea digits(%rip),%rsi
    mov $16,%ecx
next:
    rol $4,%r13
    mov %r13,%rax
    and $15,%eax
    movb (%rsi,%rax,1),%dl
    movb %dl,(%rbx)
    inc %rbx
    dec %ecx
    jnz next
    mov $1,%eax
    mov $1,%edi
    lea msg(%rip),%rsi
    mov $msg_end-msg,%edx
    syscall
    xor %edi,%edi
    mov $60,%eax
    syscall
fail:
    mov $1,%edi
    mov $60,%eax
    syscall
.section .rodata
digits:.ascii "0123456789abcdef"
.section .data
msg:.ascii "NATIVE_INTERPRETED_LOOP_TICKS "
ticks:.ascii "0000000000000000"
.ascii " HASH 000000008702b3ce\n"
msg_end:
.section .note.GNU-stack,"",@progbits
