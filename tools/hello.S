/* SPDX-License-Identifier: GPL-2.0-only */
.section .text
.global _start
_start:
#ifdef __x86_64__
    mov $1, %eax
    mov $1, %edi
    mov $message, %esi
    mov $message_end-message, %edx
    syscall
    mov $60, %eax
    xor %edi, %edi
    syscall
#else
    mov $4, %eax
    mov $1, %ebx
    mov $message, %ecx
    mov $message_end-message, %edx
    int $0x80
    mov $1, %eax
    xor %ebx, %ebx
    int $0x80
#endif

.section .rodata
message: .ascii "Merhaba: Linux ELF ABI / hello\n"
message_end:
.section .note.GNU-stack,"",@progbits
