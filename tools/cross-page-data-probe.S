/* SPDX-License-Identifier: GPL-2.0-only */
/* Ordinary ELF64 data operations spanning separately committed pages.
 * CASE 0–3: LDDQU, MOVSD load/store and immediate word MOV.
 * CASE 4–7: the equivalent denied operation with a protected second page.
 * CASE 8–11: same-page controls; CASE 12–13: spanning read-only source.
 * Fixtures use private anonymous data only; no executable mapping. */
#ifndef CROSS_CASE
#define CROSS_CASE 0
#endif
#if CROSS_CASE < 0 || CROSS_CASE > 13
#error invalid probe case
#endif
#define CROSS_OP (CROSS_CASE % 4)
#define CROSS_DENIED (CROSS_CASE >= 4 && CROSS_CASE < 8)
#if CROSS_CASE >= 8 && CROSS_CASE < 12
#define BOUNDARY 2048
#else
#define BOUNDARY 4096
#endif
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
    shr $32,%rax
    test %eax,%eax
    jz fail
    mov %r12,%rdi
    call alloc
    lea 4096(%r12),%rdi
    call alloc
    lea BOUNDARY-16(%r12),%r13
    xor %ebx,%ebx
1:  movb %bl,(%r13,%rbx)
    inc %ebx
    cmp $32,%ebx
    jne 1b
    lea begin(%rip),%rsi
    mov $begin_end-begin,%edx
    call output
#if CROSS_DENIED || CROSS_CASE >= 12
    mov $10,%eax
    lea 4096(%r12),%rdi
    mov $4096,%esi
#if CROSS_DENIED && (CROSS_OP == 0 || CROSS_OP == 1)
    xor %edx,%edx /* PROT_NONE */
#else
    mov $1,%edx /* PROT_READ, deny destination writes */
#endif
    syscall
    test %rax,%rax
    jne fail
#endif
#if CROSS_OP == 0
    lddqu BOUNDARY-3(%r12),%xmm2
    movups %xmm2,result(%rip)
#if !CROSS_DENIED
    lea result(%rip),%rdi
    mov $13,%ebx
    mov $16,%ecx
    jmp compare_loop
#endif
#elif CROSS_OP == 1
    movsd BOUNDARY-4(%r12),%xmm3
    movsd %xmm3,result(%rip)
#if !CROSS_DENIED
    lea result(%rip),%rdi
    mov $12,%ebx
    mov $8,%ecx
    jmp compare_loop
#endif
#elif CROSS_OP == 2
    movsd constants(%rip),%xmm4
    movsd %xmm4,BOUNDARY-4(%r12)
#if !CROSS_DENIED
    cmpb $11,BOUNDARY-5(%r12)
    jne fail
    cmpb $20,BOUNDARY+4(%r12)
    jne fail
    lea BOUNDARY-4(%r12),%rdi
    mov $0x71,%ebx
    mov $8,%ecx
    jmp compare_loop
#endif
#else
    movw $0x1234,BOUNDARY-1(%r12)
#if !CROSS_DENIED
    cmpb $14,BOUNDARY-2(%r12)
    jne fail
    cmpb $0x34,BOUNDARY-1(%r12)
    jne fail
    cmpb $0x12,BOUNDARY(%r12)
    jne fail
    cmpb $17,BOUNDARY+1(%r12)
    jne fail
    jmp okay
#endif
#endif
#if CROSS_DENIED
    lea unexpected(%rip),%rsi
    mov $unexpected_end-unexpected,%edx
    call output
    mov $99,%edi
    jmp exit
#endif
compare_loop:
    cmpb %bl,(%rdi)
    jne fail
    inc %rdi
    inc %ebx
    dec %ecx
    jnz compare_loop
okay:
    lea success(%rip),%rsi
    mov $success_end-success,%edx
    call output
    xor %edi,%edi
    jmp exit
alloc:
    mov $10,%eax
    mov $4096,%esi
    mov $3,%edx
    syscall
    test %rax,%rax
    jne fail
    ret
output:
    mov $1,%eax
    mov $1,%edi
    syscall
    ret
fail:
    lea error(%rip),%rsi
    mov $error_end-error,%edx
    call output
    mov $1,%edi
exit:
    mov $60,%eax
    syscall
.section .rodata
begin:.ascii "CROSS_PAGE_DATA_BEGIN\n"
begin_end:
success:.ascii "CROSS_PAGE_DATA_OK\n"
success_end:
error:.ascii "CROSS_PAGE_DATA_FAIL\n"
error_end:
unexpected:.ascii "CROSS_PAGE_DATA_PROTECTED_UNEXPECTED_SUCCESS\n"
unexpected_end:
.balign 8
constants:.byte 0x71,0x72,0x73,0x74,0x75,0x76,0x77,0x78
.section .bss
.balign 16
result:.skip 16
.section .note.GNU-stack,"",@progbits
