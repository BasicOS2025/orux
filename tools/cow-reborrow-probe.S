/* SPDX-License-Identifier: GPL-2.0-only */
/* Pressure test: a snapshot forks again, retaining inherited dirty and
 * untouched pages through original ancestor and immediate parent writes. */
#if defined(REBORROW_BROWSER_GEOMETRY) && defined(REBORROW_PARENT_HIGH)
#error Select only one high-private fixture variant
#endif
.section .text
.global _start
_start:
    cmpq $2,(%rsp)
    jae parent_stage
#ifdef REBORROW_ORIGIN_EXIT
    /* Reserve two inherited, non-CLOEXEC pipes across the real exec.
       The root releases the grandchild only after waitpid reaps its origin. */
    lea lifetime_pipe(%rip),%rdi
    call new_pipe
    mov lifetime_pipe(%rip),%edi
    mov $120,%esi
    call dup_target
    mov lifetime_pipe+4(%rip),%edi
    mov $121,%esi
    call dup_target
    lea done_pipe(%rip),%rdi
    call new_pipe
    mov done_pipe(%rip),%edi
    mov $122,%esi
    call dup_target
    mov done_pipe+4(%rip),%edi
    mov $123,%esi
    call dup_target
#endif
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
#ifdef REBORROW_ORIGIN_EXIT
    mov $121,%edi
    call put_token
    mov $122,%edi
    call get_token
#endif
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
    call allocate_pages
#ifdef REBORROW_BROWSER_GEOMETRY
    /* Original zygote's private high backing, inherited by every COW child. */
    mov $9,%eax
    movabs $0x600000000,%rdi
    mov $41943040,%esi
    xor %edx,%edx
    mov $0x22,%r10d
    mov $-1,%r8d
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%rbp
    mov $10,%eax
    mov %rbp,%rdi
    mov $41943040,%esi
    mov $3,%edx
    syscall
    test %rax,%rax
    jne fail
    movb $0x31,(%rbp)
    movb $0x32,41943039(%rbp)
#endif
    jmp parent_ready
allocate_pages:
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
    movb $0x33,8192(%r12)
    movb $0x44,12288(%r12)
    ret
parent_ready:
    lea p1(%rip),%rdi
    call new_pipe
    lea p2(%rip),%rdi
    call new_pipe
    lea result_pipe(%rip),%rdi
    call new_pipe
    lea grand_go(%rip),%rdi
    call new_pipe
    lea child_done(%rip),%rdi
    call new_pipe
#ifdef REBORROW_PRESSURE_FOUR
    lea pressure_pipe(%rip),%rdi
    call new_pipe
#endif
    mov $0x20000011,%edi
    call fork
    test %rax,%rax
    js fail
    jz child1
    mov %rax,%r13
    mov $0x20000011,%edi
    call fork
    test %rax,%rax
    js fail
    jz child2
    mov %rax,%r14
#ifdef REBORROW_PRESSURE_FOUR
    xor %ebx,%ebx
pressure_fork:
    mov $0x20000011,%edi
    call fork
    test %rax,%rax
    js fail
    jz pressure_child
    lea pressure_pids(%rip),%rdx
    mov %rax,(%rdx,%rbx,8)
    inc %ebx
    cmp $4,%ebx
    jb pressure_fork
#endif
    mov p1+4(%rip),%edi
    call put_token
    /* Child1 created grandchild and wrote private pages after fork. */
    mov result_pipe(%rip),%edi
    call get_token
#ifdef REBORROW_PARENT_EXIT
    /* The immediate snapshot owner exits before the grandchild runs.
       A fresh sibling may reuse its returned private arena. */
    mov %r13,%rdi
    call wait_one
    mov $0x20000011,%edi
    call fork
    test %rax,%rax
    js fail
    jz pressure_child
    mov %rax,%r13
#endif
    movb $0x71,(%r12)
    movb $0x72,4096(%r12)
    movb $0x73,8192(%r12)
    movb $0x74,12288(%r12)
#ifdef REBORROW_BROWSER_GEOMETRY
    movb $0x71,(%rbp)
    movb $0x72,41943039(%rbp)
#endif
#ifndef REBORROW_ORIGIN_EXIT
    mov grand_go+4(%rip),%edi
    call put_token
#endif
    mov p2+4(%rip),%edi
    call put_token
#ifdef REBORROW_PRESSURE_FOUR
    xor %ebx,%ebx
pressure_release:
    mov pressure_pipe+4(%rip),%edi
    call put_token
    inc %ebx
#ifdef REBORROW_PARENT_EXIT
    cmp $5,%ebx
#else
    cmp $4,%ebx
#endif
    jb pressure_release
    xor %ebx,%ebx
pressure_wait:
    lea pressure_pids(%rip),%rdx
    mov (%rdx,%rbx,8),%rdi
    call wait_one
    inc %ebx
    cmp $4,%ebx
    jb pressure_wait
#endif
#ifndef REBORROW_ORIGIN_EXIT
    mov %r13,%rdi
    call wait_one
#endif
#ifdef REBORROW_PARENT_EXIT
    mov child_done(%rip),%edi
    call get_token
#endif
    mov %r14,%rdi
    call wait_one
    cmpb $0x71,(%r12)
    jne fail
    cmpb $0x72,4096(%r12)
    jne fail
    cmpb $0x73,8192(%r12)
    jne fail
    cmpb $0x74,12288(%r12)
    jne fail
    jmp exit_ok
child1:
    mov p1(%rip),%edi
    call get_token
    cmpb $0x11,(%r12)
    jne fail
    movb $0x51,(%r12)
#ifdef REBORROW_BROWSER_GEOMETRY
    /* Match the observed browser's dozens of dirty pages. */
    lea 32768(%r12),%rsi
    mov $55,%ecx
1:  movb $0x55,(%rsi)
    add $4096,%rsi
    dec %ecx
    jne 1b
    movb $0x51,(%rbp)
    movb $0x52,41943039(%rbp)
#endif
#ifdef REBORROW_PARENT_GROWTH
#ifndef REBORROW_GROWTH_BYTES
#define REBORROW_GROWTH_BYTES 2097152
#endif
    /* Allocate and touch a fresh low extent in the immediate
       snapshot owner before its nested fork. The new child must copy,
       never borrow, this newly allocated private region. */
    mov $9,%eax
    xor %edi,%edi
    mov $REBORROW_GROWTH_BYTES,%esi
    mov $3,%edx
    mov $0x22,%r10d
    mov $-1,%r8d
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%rbx
    movb $0x81,(%rbx)
    movb $0x82,REBORROW_GROWTH_BYTES-1(%rbx)
#endif
#ifdef REBORROW_PARENT_HIGH
    /* Reserve a genuine high VA range, then commit private backing.
       The nested fork must also copy this separate backing. */
    mov $9,%eax
    movabs $0x500000000,%rdi
    mov $16777216,%esi
    xor %edx,%edx
    mov $0x22,%r10d
    mov $-1,%r8d
    xor %r9d,%r9d
    syscall
    test %rax,%rax
    js fail
    mov %rax,%rbp
    movabs $0x100000000,%rcx
    cmp %rcx,%rbp
    jb fail
    mov $10,%eax
    mov %rbp,%rdi
    mov $16777216,%esi
    mov $3,%edx
    syscall
    test %rax,%rax
    jne fail
    movb $0x41,(%rbp)
    movb $0x42,16777215(%rbp)
#endif
#ifdef EXTRA_POOL_PRESSURE_BYTES
    /* A named temporary file, retained across the fork. */
    mov $2,%eax
    lea pressure_name(%rip),%rdi
    mov $0x242,%esi
    mov $0600,%edx
    syscall
    test %rax,%rax
    js fail
    mov %eax,pressure_fd(%rip)
    mov $1,%eax
    mov $1,%edi
    lea pressure_open(%rip),%rsi
    mov $pressure_open_end-pressure_open,%edx
    syscall
    mov pressure_fd(%rip),%edi
    mov $EXTRA_POOL_PRESSURE_BYTES,%esi
    mov $77,%eax
    syscall
    test %rax,%rax
    jne fail
    mov $1,%eax
    mov $1,%edi
    lea pressure_ok(%rip),%rsi
    mov $pressure_ok_end-pressure_ok,%edx
    syscall
#endif
    mov $0x11,%edi
    call fork
    test %rax,%rax
    js fail
    jz grandchild
    mov %rax,%r15
    movb $0x61,(%r12)
    movb $0x62,4096(%r12)
#ifdef REBORROW_BROWSER_GEOMETRY
    movb $0x61,(%rbp)
    movb $0x62,41943039(%rbp)
#endif
#ifdef REBORROW_PARENT_GROWTH
    movb $0x91,(%rbx)
    movb $0x92,REBORROW_GROWTH_BYTES-1(%rbx)
#endif
#ifdef REBORROW_PARENT_HIGH
    movb $0x51,(%rbp)
    movb $0x52,16777215(%rbp)
#endif
    mov result_pipe+4(%rip),%edi
    call put_token
#ifdef REBORROW_PARENT_EXIT
    jmp exit_ok
#endif
    mov child_done(%rip),%edi
    call get_token
    mov %r15,%rdi
    call wait_one
    cmpb $0x61,(%r12)
    jne fail
    cmpb $0x62,4096(%r12)
#ifdef REBORROW_BROWSER_GEOMETRY
    jne fail
    cmpb $0x61,(%rbp)
    jne fail
    cmpb $0x62,41943039(%rbp)
#endif
    jne fail
#ifdef REBORROW_PARENT_GROWTH
    cmpb $0x91,(%rbx)
    jne fail
    cmpb $0x92,REBORROW_GROWTH_BYTES-1(%rbx)
    jne fail
#endif
#ifdef REBORROW_PARENT_HIGH
    cmpb $0x51,(%rbp)
    jne fail
    cmpb $0x52,16777215(%rbp)
    jne fail
#endif
    cmpb $0x33,8192(%r12)
    jne fail
    cmpb $0x44,12288(%r12)
    jne fail
#ifdef REBORROW_ORIGIN_EXIT
    mov $123,%edi
    call put_token
#endif
    jmp exit_ok
grandchild:
#ifdef REBORROW_ORIGIN_EXIT
    mov $120,%edi
#else
    mov grand_go(%rip),%edi
#endif
    call get_token
    cmpb $0x51,(%r12)
    jne fail
    cmpb $0x22,4096(%r12)
    jne fail
    cmpb $0x33,8192(%r12)
    jne fail
    cmpb $0x44,12288(%r12)
    jne fail
#ifdef REBORROW_PARENT_GROWTH
    cmpb $0x81,(%rbx)
    jne fail
    cmpb $0x82,REBORROW_GROWTH_BYTES-1(%rbx)
    jne fail
    movb $0xe1,(%rbx)
    movb $0xe2,REBORROW_GROWTH_BYTES-1(%rbx)
#endif
#ifdef REBORROW_PARENT_HIGH
    cmpb $0x41,(%rbp)
    jne fail
    cmpb $0x42,16777215(%rbp)
    jne fail
    movb $0x61,(%rbp)
    movb $0x62,16777215(%rbp)
#endif
#ifdef REBORROW_BROWSER_GEOMETRY
    cmpb $0x51,(%rbp)
    jne fail
    cmpb $0x52,41943039(%rbp)
    jne fail
    lea 32768(%r12),%rsi
    mov $55,%ecx
2:  cmpb $0x55,(%rsi)
    jne fail
    movb $0xee,(%rsi)
    add $4096,%rsi
    dec %ecx
    jne 2b
    movb $0xa1,(%rbp)
    movb $0xa2,41943039(%rbp)
#endif
    movb $0xa1,(%r12)
    movb $0xa2,4096(%r12)
    movb $0xa3,8192(%r12)
    movb $0xa4,12288(%r12)
    mov child_done+4(%rip),%edi
    call put_token
    jmp exit_ok
child2:
    mov p2(%rip),%edi
    call get_token
    cmpb $0x11,(%r12)
    jne fail
    cmpb $0x22,4096(%r12)
    jne fail
    cmpb $0x33,8192(%r12)
    jne fail
    cmpb $0x44,12288(%r12)
    jne fail
    movb $0xb1,(%r12)
    movb $0xb2,4096(%r12)
    jmp exit_ok
#ifdef REBORROW_PRESSURE_FOUR
pressure_child:
    mov pressure_pipe(%rip),%edi
    call get_token
    cmpb $0x11,(%r12)
    jne fail
    cmpb $0x22,4096(%r12)
    jne fail
    cmpb $0x33,8192(%r12)
    jne fail
    cmpb $0x44,12288(%r12)
    jne fail
    movb $0xc1,(%r12)
    jmp exit_ok
#endif
fork:
    mov $56,%eax
    xor %esi,%esi
    xor %edx,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    ret
#ifdef REBORROW_ORIGIN_EXIT
dup_target:
    mov $33,%eax
    syscall
    cmp %rsi,%rax
    jne fail
    ret
#endif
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
success:.ascii "COW_REBORROW_ISOLATION_OK\n"
success_end:
failure:.ascii "COW_REBORROW_ISOLATION_FAIL\n"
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
grand_go:.skip 8
child_done:.skip 8
pressure_pipe:.skip 8
pressure_pids:.skip 32
lifetime_pipe:.skip 8
done_pipe:.skip 8
status:.skip 4
received:.skip 1
.section .note.GNU-stack,"",@progbits


#ifdef EXTRA_POOL_PRESSURE_BYTES
.section .data
pressure_fd: .long 0
pressure_name: .asciz "/tmp/metadata-pressure"
pressure_open: .ascii "POOL_PRESSURE_OPEN_OK\n"
pressure_open_end:
pressure_ok: .ascii "POOL_PRESSURE_FILE_OK\n"
pressure_ok_end:
#endif
