/* SPDX-License-Identifier: GPL-2.0-only */
/* Real socket edge transitions must not be lost between epoll waits. */
.section .text
.global _start
_start:
    mov $53,%eax
    mov $1,%edi
    mov $0x801,%esi
    xor %edx,%edx
    lea pair(%rip),%r10
    syscall
    test %rax,%rax
    jne fail
    mov $291,%eax
    xor %edi,%edi
    syscall
    test %rax,%rax
    js fail
    mov %eax,%r12d
    mov $233,%eax
    mov %r12d,%edi
    mov $1,%esi
    mov pair+4(%rip),%edx
    lea read_event(%rip),%r10
    syscall
    test %rax,%rax
    jne fail
    call write_byte
    call wait_read
    call read_byte
    /* No polling while empty: the real transition must be retained. */
    call write_byte
    call wait_read
    call read_byte
    mov $233,%eax
    mov %r12d,%edi
    mov $1,%esi
    mov pair(%rip),%edx
    lea write_event(%rip),%r10
    syscall
    test %rax,%rax
    jne fail
    call wait_write
    /* Fill until actual EAGAIN; the stream capacity may change. */
    mov $256,%r14d
fill_socket:
    mov $1,%eax
    mov pair(%rip),%edi
    lea fullbuf(%rip),%rsi
    mov $4096,%edx
    syscall
    cmp $-11,%rax
    je full_socket
    test %rax,%rax
    jle fail
    dec %r14d
    jnz fill_socket
    jmp fail
full_socket:
    /* Drain the first byte only, with no polling while full. */
    call read_byte
    call wait_write
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    xor %edi,%edi
    mov $60,%eax
    syscall
write_byte:
    mov $1,%eax
    mov pair(%rip),%edi
    lea token(%rip),%rsi
    mov $1,%edx
    syscall
    cmp $1,%rax
    jne fail
    ret
read_byte:
    mov $0,%eax
    mov pair+4(%rip),%edi
    lea receive(%rip),%rsi
    mov $1,%edx
    syscall
    cmp $1,%rax
    jne fail
    ret
wait_read:
    mov $232,%eax
    mov %r12d,%edi
    lea events(%rip),%rsi
    mov $4,%edx
    xor %r10d,%r10d
    syscall
    cmp $1,%rax
    jne fail
    testl $1,events(%rip)
    jz fail
    ret
wait_write:
    mov $232,%eax
    mov %r12d,%edi
    lea events(%rip),%rsi
    mov $4,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    jle fail
    testl $4,events(%rip)
    jnz has_write
    cmp $2,%rax
    jne fail
    testl $4,events+12(%rip)
    jz fail
has_write:
    ret
fail:
    mov $1,%eax
    mov $1,%edi
    lea bad(%rip),%rsi
    mov $bad_end-bad,%edx
    syscall
    mov $1,%edi
    mov $60,%eax
    syscall
.section .rodata
token:.byte 0x35
read_event:.long 0x80000001
.quad 1
write_event:.long 0x80000004
.quad 2
ok:.ascii "EPOLL_EDGE_OK\n"
ok_end:
bad:.ascii "EPOLL_EDGE_FAIL\n"
bad_end:
.section .bss
.balign 8
pair:.skip 8
receive:.skip 1
events:.skip 48
fullbuf:.skip 4096
.section .note.GNU-stack,"",@progbits
