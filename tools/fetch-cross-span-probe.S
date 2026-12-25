/* SPDX-License-Identifier: GPL-2.0-only */
/* An instruction spanning two separately committed high mappings must
 * fetch every byte only while both mappings have execute permission. */
.section .text
.global _start
_start:
    mov $9,%eax
    xor %edi,%edi
    mov $67108864,%esi
    xor %edx,%edx
    mov $0x22,%r10d
    mov $-1,%r8d
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r12
    mov %r12,%rdi
    call rwx
    movb $0xb8,4094(%r12) /* mov eax, imm32; ret */
    movb $0x78,4095(%r12)
    lea 4096(%r12),%rdi
    call rwx
    movb $0x56,4096(%r12)
    movb $0x34,4097(%r12)
    movb $0x12,4098(%r12)
    movb $0xc3,4099(%r12)
    lea 4094(%r12),%r13
    call *%r13
    cmp $0x12345678,%eax
    jne fail
    /* Fork a child to remove execute on exactly the second mapping. The
     * original process retains its mapping and must still execute it. */
    mov $56,%eax
    mov $17,%edi
    xor %esi,%esi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    test %rax,%rax
    js fail
    jz child
    mov %rax,%rdi
    mov $61,%eax
    lea status(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    jle fail
    cmpl $4,status(%rip) /* BasicOS unsupported/non-executable fault */
    jne fail
    call *%r13
    cmp $0x12345678,%eax
    jne fail
    lea okay(%rip),%rsi
    mov $okay_end-okay,%edx
    xor %ebx,%ebx
    jmp finish
child:
    mov $10,%eax
    lea 4096(%r12),%rdi
    mov $4096,%esi
    mov $3,%edx
    syscall
    test %rax,%rax
    jne fail
    call *%r13
    /* Getting here means NX is broken, so return unexpected status 0. */
    xor %edi,%edi
    mov $60,%eax
    syscall
rwx:
    mov $10,%eax
    mov $4096,%esi
    mov $7,%edx
    syscall
    test %rax,%rax
    jne fail
    ret
fail:
    lea bad(%rip),%rsi
    mov $bad_end-bad,%edx
    mov $1,%ebx
finish:
    mov $1,%eax
    mov $1,%edi
    syscall
    mov %ebx,%edi
    mov $60,%eax
    syscall
.section .rodata
okay:.ascii "FETCH_CROSS_SPAN_NX_OK\n"
okay_end:
bad:.ascii "FETCH_CROSS_SPAN_NX_FAIL\n"
bad_end:
.section .bss
.balign 4
status:.skip 4
.section .note.GNU-stack,"",@progbits
