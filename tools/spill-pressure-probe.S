/* SPDX-License-Identifier: GPL-2.0-only */
/* Ordinary scheduled application's committed anonymous working set.
 * Keep every live range distinct, validate data, and release it on exit. */
#ifndef COMMIT_CHUNKS
#define COMMIT_CHUNKS 80
#endif
#define CHUNK_BYTES 8388608
.section .text
.global _start
_start:
    cmpq $2,(%rsp)
    jae child
    mov $2,%r15d
root_spawn:
    mov $57,%eax
    syscall
    test %rax,%rax
    js fail
    jnz supervisor
    lea self(%rip),%rdi
    lea args(%rip),%rsi
    mov %rdi,(%rsi)
    lea mode(%rip),%rax
    mov %rax,8(%rsi)
    movq $0,16(%rsi)
    xor %edx,%edx
    mov $59,%eax
    syscall
    jmp fail
supervisor:
    mov %rax,%r12
    mov $61,%eax
    mov %r12,%rdi
    lea status(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    cmp %r12,%rax
    jne fail
    cmpl $0,status(%rip)
    jne fail
    dec %r15d
    jnz root_spawn
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    xor %edi,%edi
    jmp finish
child:
    mov $9,%eax
    movabs $0x500000000,%rdi
    mov $(COMMIT_CHUNKS*CHUNK_BYTES),%esi
    xor %edx,%edx
    mov $0x22,%r10d
    mov $-1,%r8d
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r12
    mov %rax,%r13
    xor %r14d,%r14d
commit:
    mov $10,%eax
    mov %r13,%rdi
    mov $CHUNK_BYTES,%esi
    mov $3,%edx
    syscall
    test %rax,%rax
#ifdef EXPECT_DENIAL
    je committed
    cmp $-12,%rax
    jne fail
    test %r14d,%r14d
    jz fail
    mov %r14d,%r15d
    jmp verify
committed:
#else
    jne fail
#endif
    cmpb $0,(%r13)
    jne fail
    cmpb $0,CHUNK_BYTES-1(%r13)
    jne fail
    mov %r14b,(%r13)
    mov %r14d,%eax
    xorb $0x5a,%al
    mov %al,CHUNK_BYTES-1(%r13)
    add $CHUNK_BYTES,%r13
    inc %r14d
    cmp $COMMIT_CHUNKS,%r14d
    jb commit
#ifdef EXPECT_DENIAL
    jmp fail
#else
    mov $COMMIT_CHUNKS,%r15d
#endif
verify:
    mov %r12,%r13
    xor %r14d,%r14d
check:
    cmp %r14b,(%r13)
    jne fail
    mov %r14d,%eax
    xorb $0x5a,%al
    cmp %al,CHUNK_BYTES-1(%r13)
    jne fail
    add $CHUNK_BYTES,%r13
    inc %r14d
    cmp %r15d,%r14d
    jb check
    mov $11,%eax
    mov %r12,%rdi
    mov $(COMMIT_CHUNKS*CHUNK_BYTES),%esi
    syscall
    test %rax,%rax
    jne fail
    xor %edi,%edi
    jmp finish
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
self:.asciz "/proc/self/exe"
mode:.asciz "child"
ok:.ascii "SPILL_PRESSURE_DATA_OK\n"
ok_end:
bad:.ascii "SPILL_PRESSURE_FAIL\n"
bad_end:
.section .bss
.align 8
args:.space 24
status:.space 4
.section .note.GNU-stack,"",@progbits
