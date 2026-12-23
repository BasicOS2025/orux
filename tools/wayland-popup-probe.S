/* SPDX-License-Identifier: GPL-2.0-only */
/* Native guest: parse real configure events, place layer parent popup,
   paint SHM-backed panel and popup, then destroy the popup. */
.global _start
.section .text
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
    mov $setup,%esi
    mov $setup_end-setup,%edx
    call write_msg
    mov $10,%r15d
    call read_events
    mov %eax,panel_ack+8
    mov $panel_ack,%esi
    mov $panel_ack_end-panel_ack,%edx
    call write_msg
    mov $46,%eax
    mov %r13,%rdi
    mov $msg_header,%esi
    xor %edx,%edx
    syscall
    cmp $16,%rax
    jne fail
    mov $base_frame,%esi
    mov $base_frame_end-base_frame,%edx
    call write_msg
    mov $popup_setup,%esi
    mov $popup_setup_end-popup_setup,%edx
    call write_msg
    mov $22,%r15d
    call read_events
    cmpb $1,geometry_ok
    jne fail
    mov %eax,popup_ack+8
    mov $popup_ack,%esi
    mov $popup_ack_end-popup_ack,%edx
    call write_msg
    /* Destroy role and surfaces, compositor must remove only popup overlay. */
    mov $destroy_msg,%esi
    mov $destroy_end-destroy_msg,%edx
    call write_msg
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
/* Send precisely the requested wire byte stream. */
write_msg:
    mov %edx,%r14d
    mov $1,%eax
    mov %r13,%rdi
    syscall
    cmp %r14,%rax
    jne fail
    ret
/* Parse actual compositor wire event replies. Return requested configure
   serial (object r15) and validate popup geometry if present. */
read_events:
    mov $0,%eax
    mov %r13,%rdi
    mov $events,%esi
    mov $4096,%edx
    syscall
    test %rax,%rax
    jle fail
    mov %rax,%r14
    mov $events,%rbx
parse:
    cmp $8,%r14
    jb fail
    mov 4(%rbx),%ecx
    mov %ecx,%edx
    shr $16,%ecx
    cmp $8,%ecx
    jb fail
    cmp %rcx,%r14
    jb fail
    and $65535,%edx
    test %edx,%edx
    jne next
    cmpl $23,(%rbx)
    jne not_popup
    cmp $24,%ecx
    jne fail
    cmpl $50,8(%rbx)
    jne fail
    cmpl $-40,12(%rbx)
    jne fail
    cmpl $80,16(%rbx)
    jne fail
    cmpl $40,20(%rbx)
    jne fail
    movb $1,geometry_ok
not_popup:
    cmp %r15d,(%rbx)
    jne next
    cmp $12,%ecx
    jb fail
    mov 8(%rbx),%eax
    test %eax,%eax
    jz fail
    ret
next:
    add %rcx,%rbx
    sub %rcx,%r14
    jmp parse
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
buffer_name: .asciz "basicos-popup-probe"
socket_name: .short 1
.asciz "/tmp/orux-wayland-0"
socket_end:
.balign 4
setup:
.long 1,0x000c0001,2
.long 2,0x00280000,1,14
.asciz "wl_compositor"
.balign 4
.long 1,3
.long 2,0x00200000,2,7
.asciz "wl_shm"
.balign 4
.long 1,4
.long 2,0x00240000,3,12
.asciz "xdg_wm_base"
.balign 4
.long 1,5
.long 2,0x00240000,4,10
.asciz "wl_output"
.balign 4
.long 1,6
.long 2,0x002c0000,5,20
.asciz "zwlr_layer_shell_v1"
.balign 4
.long 1,7
.long 3,0x000c0000,8
.long 3,0x000c0000,9
.long 7,0x00240000,10,8,6,2,6
.asciz "panel"
.balign 4
.long 10,0x00100000,800,32
.long 10,0x000c0001,14
.long 8,0x00080006
setup_end:
pool: .long 4,0x00100000,11,16384
base_frame:
.long 11,0x00200000,12,0,64,64,256,1
.long 8,0x00140001,12,0,0
.long 8,0x00080006
base_frame_end:
popup_setup:
.long 5,0x000c0001,21
.long 21,0x00100001,80,40
.long 21,0x00180002,10,0,40,32
.long 21,0x000c0003,7
.long 21,0x000c0004,7
.long 21,0x000c0005,3
.long 5,0x00100002,22,9
.long 22,0x00140002,23,0,21
.long 21,0x00080000
.long 10,0x000c0005,23
.long 9,0x00080006
popup_setup_end:
destroy_msg:
.long 23,0x00080000
.long 22,0x00080000
.long 9,0x00080000
destroy_end:
success: .ascii "WAYLAND_LAYER_POPUP_GUEST_OK: verified configure 50,-40 80x40, real popup SHM, destroy\n"
success_end:
failure: .ascii "WAYLAND_LAYER_POPUP_GUEST_FAIL\n"
failure_end:
.balign 4
pixels: .fill 4096,4,0x0055cc77
.section .data
.balign 8
iov: .quad pool,16
control: .quad 20
.long 1,1
fd_value: .long 0
.long 0
msg_header: .quad 0,0,iov,1,control,24
.long 0,0
panel_ack: .long 10,0x000c0006,0
panel_ack_end:
popup_ack:
.long 22,0x000c0004,0
.long 9,0x00140001,12,0,0
.long 9,0x00080006
popup_ack_end:
geometry_ok: .byte 0
.section .bss
.balign 16
events: .skip 4096
.section .note.GNU-stack,"",@progbits
