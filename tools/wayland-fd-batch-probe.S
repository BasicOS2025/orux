/* SPDX-License-Identifier: GPL-2.0-only */
/* Two independent memfd SHM pools received in one SCM_RIGHTS batch, with second request fragmented. */
.section .text
.global _start
_start:
    mov $319,%eax
    mov $buffer_name,%edi
    mov $2,%esi
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r12
    mov %eax,fd_value
    mov $77,%eax
    mov %r12,%rdi
    mov $16384,%esi
    syscall
    test %rax,%rax
    jne fail
    mov $18,%eax
    mov %r12,%rdi
    mov $pixels,%esi
    mov $16384,%edx
    xor %r10d,%r10d
    syscall
    cmp $16384,%rax
    jne fail
    mov $319,%eax
    mov $buffer_name,%edi
    mov $2,%esi
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r14
    mov %eax,fd_second
    mov $77,%eax
    mov %r14,%rdi
    mov $16384,%esi
    syscall
    test %rax,%rax
    jne fail
    mov $18,%eax
    mov %r14,%rdi
    mov $other_pixels,%esi
    mov $16384,%edx
    xor %r10d,%r10d
    syscall
    cmp $16384,%rax
    jne fail
    mov $41,%eax
    mov $1,%edi
    mov $1,%esi
    xor %edx,%edx
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r13
    mov $42,%eax
    mov %r13,%rdi
    mov $socket_name,%esi
    mov $socket_end-socket_name,%edx
    syscall
    test %rax,%rax
    jne fail
    mov $1,%eax
    mov %r13,%rdi
    mov $setup,%esi
    mov $setup_end-setup,%edx
    syscall
    cmp $setup_end-setup,%rax
    jne fail
    mov $46,%eax
    mov %r13,%rdi
    mov $msg_header,%esi
    xor %edx,%edx
    syscall
    cmp $21,%rax
    jne fail
    mov $1,%eax
    mov %r13,%rdi
    mov $pool_request+21,%esi
    mov $11,%edx
    syscall
    cmp $11,%rax
    jne fail
    mov $1,%eax
    mov %r13,%rdi
    mov $present,%esi
    mov $present_end-present,%edx
    syscall
    cmp $present_end-present,%rax
    jne fail
    mov $3,%eax
    mov %r14,%rdi
    syscall
    mov $3,%eax
    mov %r13,%rdi
    syscall
    mov $3,%eax
    mov %r12,%rdi
    syscall
    mov $1,%eax
    mov $1,%edi
    mov $success,%esi
    mov $success_end-success,%edx
    syscall
    xor %edi,%edi
    jmp exit
fail:
    mov $1,%eax
    mov $1,%edi
    mov $failure,%esi
    mov $failure_end-failure,%edx
    syscall
    mov $1,%edi
exit:
    mov $60,%eax
    syscall
.section .rodata
buffer_name: .asciz "orux-wayland-demo"
socket_name: .short 1
.asciz "/tmp/orux-wayland-0"
socket_end:
.align 4
setup:
.long 1,0x000c0001,2
/* wl_registry.bind(wl_compositor, version 1, new id 3) */
.long 2,0x00280000,1,14
.asciz "wl_compositor"
.balign 4
.long 1,3
/* wl_registry.bind(wl_shm, version 1, new id 4) */
.long 2,0x00200000,2,7
.asciz "wl_shm"
.balign 4
.long 1,4
.long 3,0x000c0000,5
setup_end:
pool_request: .long 4,0x00100000,6,16384,4,0x00100000,8,16384
present:
.long 6,0x00200000,7,0,64,64,256,1
.long 5,0x00140001,7,0,0
.long 5,0x00080006
 .long 8,0x00200000,9,0,64,64,256,1
.long 5,0x00140001,9,0,0
.long 5,0x00080006
present_end:
success: .ascii "WAYLAND_FD_BATCH_GUEST_OK: two memfds, ordered split request, two frames\n"
success_end:
failure: .ascii "WAYLAND_FD_BATCH_GUEST_FAIL\n"
failure_end:
.align 4
pixels:
.rept 16
.fill 64,4,0x002a4765
.endr
.rept 16
.fill 64,4,0x0031bdab
.endr
.rept 16
.fill 64,4,0x00ecb344
.endr
.rept 16
.fill 64,4,0x00c85f61
.endr
.balign 4
other_pixels:
.fill 4096,4,0x0055cc77
.section .data
.align 8
iov: .quad pool_request,21
control: .quad 24
.long 1,1
fd_value: .long 0
fd_second: .long 0
msg_header:
.quad 0,0,iov,1,control,24
.long 0,0
.section .note.GNU-stack,"",@progbits
