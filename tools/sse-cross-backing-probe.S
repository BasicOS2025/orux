/* SPDX-License-Identifier: GPL-2.0-only */
/* Separately committed adjacent high virtual pages map to different
 * physical extents. Exercise real unaligned CPU vector stores and loads
 * crossing the virtual page boundary, preserving neighboring bytes. */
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
    movb $0x5a,4087(%r12)
    movb $0x6b,4104(%r12)
    lea 4072(%r12),%rdx
    movups pattern(%rip),%xmm7
    movups %xmm7,16(%rdx)
    movups 16(%rdx),%xmm8
    movups %xmm8,result(%rip)
    call check_pattern
    cmpb $0x5a,4087(%r12)
    jne fail
    cmpb $0x6b,4104(%r12)
    jne fail
    lea 4093(%r12),%rdx
    movdqu pattern(%rip),%xmm3
    movdqu %xmm3,(%rdx)
    movdqu (%rdx),%xmm4
    movdqu %xmm4,result(%rip)
    call check_pattern
    mov $1,%eax
    mov $1,%edi
    lea okay(%rip),%rsi
    mov $okay_end-okay,%edx
    syscall
    xor %edi,%edi
    jmp finish
protect:
    mov $10,%eax
    mov $4096,%esi
    mov $3,%edx
    syscall
    test %rax,%rax
    jne fail
    ret
check_pattern:
    movabs $0x1122334455667788,%rax
    cmp %rax,result(%rip)
    jne fail
    movabs $0x99aabbccddeeff00,%rax
    cmp %rax,result+8(%rip)
    jne fail
    ret
fail:
    mov $1,%eax
    mov $1,%edi
    lea bad(%rip),%rsi
    mov $bad_end-bad,%edx
    syscall
    mov $1,%edi
finish:
    mov $231,%eax
    syscall
.section .rodata
.balign 16
pattern:.quad 0x1122334455667788,0x99aabbccddeeff00
okay:.ascii "SSE_CROSS_BACKING_OK\n"
okay_end:
bad:.ascii "SSE_CROSS_BACKING_FAIL\n"
bad_end:
.section .bss
.balign 16
result:.skip 16
.section .note.GNU-stack,"",@progbits

