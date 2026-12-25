/* SPDX-License-Identifier: GPL-2.0-only */
/* PIE with a genuine 32 MiB immutable load segment. A scheduled same-image
 * PID-namespace parent forks two children from its split physical image.
 * Parent writes between forks and while both snapshots are live; verify
 * the two distinct inherited values and all private writes. */
.section .text
.global _start
_start:
    cmpq $2,(%rsp)
    jae parent_stage
    mov $0x30000011,%edi
    call fork
    test %rax,%rax
    js fail
    jnz root_wait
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
root_wait:
    mov %rax,%rdi
    call wait_one
    mov $1,%eax
    mov $1,%edi
    lea success(%rip),%rsi
    mov $success_end-success,%edx
    syscall
    jmp exit_ok
parent_stage:
    mov $39,%eax
    syscall
    cmp $1,%eax
    jne fail
    mov $9,%eax
    xor %edi,%edi
    mov $167772160,%esi
    mov $3,%edx
    mov $0x22,%r10d
    mov $-1,%r8d
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r12
    movb $0x11,(%r12)
    movb $0x22,4096(%r12)
    lea p1(%rip),%rdi
    call new_pipe
    lea p2(%rip),%rdi
    call new_pipe
    lea result_pipe(%rip),%rdi
    call new_pipe
    mov $0x20000011,%edi
    call fork
    test %rax,%rax
    js fail
    jz child1
    mov %rax,%r13
    movb $0x33,(%r12)
    mov $0x20000011,%edi
    call fork
    test %rax,%rax
    js fail
    jz child2
    mov %rax,%r14
#ifdef ELASTIC_COW_TEST
    mov result_pipe(%rip),%edi
    call get_token
    mov result_pipe(%rip),%edi
    call get_token
#endif
    movb $0x66,(%r12)
    movb $0x77,4096(%r12)
    mov p1+4(%rip),%edi
    call put_token
    mov result_pipe(%rip),%edi
    call get_token
    cmpb $0x66,(%r12)
    jne fail
    cmpb $0x77,4096(%r12)
    jne fail
    mov p2+4(%rip),%edi
    call put_token
    mov result_pipe(%rip),%edi
    call get_token
    cmpb $0x66,(%r12)
    jne fail
    cmpb $0x77,4096(%r12)
    jne fail
    mov %r13,%rdi
    call wait_one
    mov %r14,%rdi
    call wait_one
    jmp exit_ok
child1:
#ifdef ELASTIC_COW_TEST
    mov $0x81,%r15d
#ifdef COW_ANON_FALLBACK_TEST
    call anon_pressure
#endif
    call spill_alloc
#endif
    mov p1(%rip),%edi
    call get_token
    cmpb $0x11,(%r12)
    jne fail
    cmpb $0x22,4096(%r12)
    jne fail
    movb $0x44,(%r12)
    movb $0x55,4096(%r12)
#ifdef ELASTIC_COW_TEST
    call spill_verify_release
#ifdef COW_ANON_FALLBACK_TEST
    call anon_verify
#endif
#endif
#ifdef COW_GRANDCHILD_TEST
    /* An ordinary fork from a COW child must copy its current
       private view, not another generation of borrowed pages. */
    mov $0x11,%edi
    call fork
    test %rax,%rax
    js fail
    jz grandchild_stage
    mov %rax,%rdi
    call wait_one
    cmpb $0x44,(%r12)
    jne fail
    cmpb $0x55,4096(%r12)
    jne fail
#endif
    mov result_pipe+4(%rip),%edi
    call put_token
    jmp exit_ok
#ifdef COW_GRANDCHILD_TEST
grandchild_stage:
    cmpb $0x44,(%r12)
    jne fail
    cmpb $0x55,4096(%r12)
    jne fail
    movb $0xa1,(%r12)
    movb $0xa2,4096(%r12)
    jmp exit_ok
#endif
child2:
#ifdef ELASTIC_COW_TEST
    mov $0x92,%r15d
#ifdef COW_ANON_FALLBACK_TEST
    call anon_pressure
#endif
    call spill_alloc
#endif
    mov p2(%rip),%edi
    call get_token
    cmpb $0x33,(%r12)
    jne fail
    cmpb $0x22,4096(%r12)
    jne fail
    movb $0x88,(%r12)
    movb $0x99,4096(%r12)
#ifdef ELASTIC_COW_TEST
    call spill_verify_release
#ifdef COW_ANON_FALLBACK_TEST
    call anon_verify
#endif
#endif
    mov result_pipe+4(%rip),%edi
    call put_token
    jmp exit_ok
#ifdef COW_ANON_FALLBACK_TEST
/* Exhaust each compact child's low VA independently. Unlike the
   existing explicit PROT_NONE high reservation, this uses ordinary
   mmap(NULL, 1 MiB, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANONYMOUS). */
anon_pressure:
    mov $64,%r13d
anon_next:
    mov $9,%eax
    xor %edi,%edi
    mov $1048576,%esi
    mov $3,%edx
    mov $0x22,%r10d
    mov $-1,%r8d
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    cmpb $0,(%rax)
    jne fail
    cmpb $0,1048575(%rax)
    jne fail
    mov %r15b,(%rax)
    mov %r15b,1048575(%rax)
    movabs $0x100000000,%rcx
    cmp %rcx,%rax
    jae anon_high
    dec %r13d
    jnz anon_next
    jmp fail
anon_high:
    mov %rax,%r14
    ret
anon_verify:
    cmp %r15b,(%r14)
    jne fail
    cmp %r15b,1048575(%r14)
    jne fail
    mov $11,%eax
    mov %r14,%rdi
    mov $1048576,%esi
    syscall
    test %rax,%rax
    jne fail
    ret
#endif
#ifdef ELASTIC_COW_TEST
/* Two live children commit the same logical 80 MiB high reservation
   beyond their initial 64 MiB private growth. Distinct endpoint bytes
   must survive until both children have allocated their spill. */
spill_alloc:
    mov $9,%eax
    xor %edi,%edi
    mov $100663296,%esi
    xor %edx,%edx
    mov $0x22,%r10d
    mov $-1,%r8d
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%rbx
    mov %rax,%rdi
    mov $83886080,%esi
    mov $3,%edx
    mov $10,%eax
    syscall
    test %rax,%rax
    jne fail
    mov %r15b,(%rbx)
    mov %r15b,83886079(%rbx)
    mov result_pipe+4(%rip),%edi
    call put_token
    ret
spill_verify_release:
    cmp %r15b,(%rbx)
    jne fail
    cmp %r15b,83886079(%rbx)
    jne fail
    mov $11,%eax
    mov %rbx,%rdi
    mov $100663296,%esi
    syscall
    test %rax,%rax
    jne fail
    ret
#endif
fork:
    mov $56,%eax
    xor %esi,%esi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    ret
new_pipe:
    mov $293,%eax
    xor %esi,%esi
    syscall
    test %rax,%rax
    jne fail
    ret
put_token:
    mov $1,%eax
    lea token(%rip),%rsi
    mov $1,%edx
    syscall
    cmp $1,%rax
    jne fail
    ret
get_token:
    xor %eax,%eax
    lea received(%rip),%rsi
    mov $1,%edx
    syscall
    cmp $1,%rax
    jne fail
    ret
wait_one:
    mov $61,%eax
    lea status(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    jle fail
    cmpl $0,status(%rip)
    jne fail
    ret
fail:
    mov $1,%eax
    mov $1,%edi
    lea failure(%rip),%rsi
    mov $failure_end-failure,%edx
    syscall
    mov $1,%edi
    jmp exit
exit_ok:
    xor %edi,%edi
exit:
    mov $231,%eax
    syscall
.section .rodata
self:.asciz "/proc/self/exe"
mode:.asciz "parent"
#ifdef COW_ANON_FALLBACK_TEST
success:.ascii "COW_ANON_HIGH_FALLBACK_OK\n"
#elif defined(COW_GRANDCHILD_TEST)
success:.ascii "COW_GRANDCHILD_ISOLATION_OK\n"
#elif defined(ELASTIC_COW_TEST)
success:.ascii "ELASTIC_COW_ISOLATION_OK\n"
#else
success:.ascii "MULTI_SPLIT_COW_ISOLATION_OK\n"
#endif
success_end:
#ifdef COW_ANON_FALLBACK_TEST
failure:.ascii "COW_ANON_HIGH_FALLBACK_FAIL\n"
#elif defined(COW_GRANDCHILD_TEST)
failure:.ascii "COW_GRANDCHILD_ISOLATION_FAIL\n"
#elif defined(ELASTIC_COW_TEST)
failure:.ascii "ELASTIC_COW_ISOLATION_FAIL\n"
#else
failure:.ascii "MULTI_SPLIT_COW_ISOLATION_FAIL\n"
#endif
failure_end:
token:.byte 1
.balign 4096
.space 33554432,0x4e
.section .bss
.balign 8
args:.skip 24
p1:.skip 8
p2:.skip 8
result_pipe:.skip 8
status:.skip 4
received:.skip 1
.section .note.GNU-stack,"",@progbits

