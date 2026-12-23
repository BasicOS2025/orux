/* SPDX-License-Identifier: GPL-2.0-only */
/* Reproduce Chrome's unaligned MOV RAX,[RCX] at virtual page offset
 * 0xffe, then verify split stores, RMW, comparisons and untouched bytes. */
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
    mov %rax,%rdi
    call protect
    lea 4096(%r12),%rdi
    call protect
    movb $0x5a,4093(%r12)
    movb $0x6b,4102(%r12)
    lea 4094(%r12),%rcx
    movabs $0x1122334455667788,%rax
    mov %rax,(%rcx)
    xor %eax,%eax
    mov (%rcx),%rax
    movabs $0x1122334455667788,%rdx
    cmp %rdx,%rax
    jne fail
    cmp %rdx,(%rcx)
    jne fail
    addq $1,(%rcx)
    inc %rdx
    cmp (%rcx),%rdx
    jne fail
    mov $5,%eax
    add %rax,(%rcx)
    add $5,%rdx
    cmp (%rcx),%rdx
    jne fail
    btsq $63,(%rcx)
    jc fail
    btq $63,(%rcx)
    jnc fail
    btrq $63,(%rcx)
    jnc fail
    cmp (%rcx),%rdx
    jne fail
    cmpb $0x5a,4093(%r12)
    jne fail
    cmpb $0x6b,4102(%r12)
    jne fail
    /* Read across adjacent read-only mappings, not requiring write. */
    lea 4096(%r12),%rdi
    mov $10,%eax
    mov $4096,%esi
    mov $1,%edx
    syscall
    test %rax,%rax
    jne fail
    lea 4094(%r12),%rcx
    mov (%rcx),%rax
    movabs $0x112233445566778e,%rdx
    cmp %rdx,%rax
    jne fail
    lea okay(%rip),%rsi
    mov $okay_end-okay,%edx
    xor %ebx,%ebx
    jmp finish
protect:
    mov $10,%eax
    mov $4096,%esi
    mov $3,%edx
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
okay:.ascii "SCALAR_CROSS_BACKING_OK\n"
okay_end:
bad:.ascii "SCALAR_CROSS_BACKING_FAIL\n"
bad_end:
.section .note.GNU-stack,"",@progbits
