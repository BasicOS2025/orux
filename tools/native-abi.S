/* SPDX-License-Identifier: GPL-2.0-only */
/* Freestanding x86_64 ELF guest: real kernel-interpreted I/O, no host libc. */
.section .text
.global _start
_start:
    mov $2,%eax
    mov $zdev,%edi
    mov $2,%esi
    xor %edx,%edx
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r12
    mov $296,%eax
    mov %r12,%rdi
    mov $write_vec,%esi
    mov $2,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    cmp $8,%rax
    jne fail
    mov $295,%eax
    mov %r12,%rdi
    mov $read_vec,%esi
    mov $2,%edx
    xor %r10d,%r10d
    xor %r8d,%r8d
    syscall
    cmp $8,%rax
    jne fail
    movl result,%eax
    cmpl $0x5855524f,%eax
    jne fail
    movl result+4,%eax
    cmpl $0x4f492d21,%eax
    jne fail
    mov $3,%eax
    mov %r12,%rdi
    syscall
    /* Connect native Wayland, write wl_display.sync(new_id=2), read done/delete_id. */
    mov $41,%eax
    mov $1,%edi
    mov $1,%esi
    xor %edx,%edx
    syscall
    test %rax,%rax
    js fail
    mov %rax,%r12
    mov $42,%eax
    mov %r12,%rdi
    mov $sockaddr,%esi
    mov $sockaddr_end-sockaddr,%edx
    syscall
    test %rax,%rax
    jne fail
    mov $1,%eax
    mov %r12,%rdi
    mov $request,%esi
    mov $12,%edx
    syscall
    cmp $12,%rax
    jne fail
    xor %eax,%eax
    mov %r12,%rdi
    mov $events,%esi
    mov $24,%edx
    syscall
    cmp $24,%rax
    jne fail
    movl events,%eax
    cmp $2,%eax
    jne fail
    movl events+4,%eax
    cmp $0x000c0000,%eax
    jne fail
    movl events+12,%eax
    cmp $1,%eax
    jne fail
    mov $3,%eax
    mov %r12,%rdi
    syscall
    mov $1,%eax
    mov $1,%edi
    mov $ok,%esi
    mov $ok_end-ok,%edx
    syscall
    xor %edi,%edi
    jmp exit
fail:
    mov $1,%eax
    mov $1,%edi
    mov $bad,%esi
    mov $bad_end-bad,%edx
    syscall
    mov $1,%edi
exit:
    mov $60,%eax
    syscall
.section .rodata
zdev: .asciz "/dev/zram0"
first: .ascii "ORUX"
second: .ascii "!-IO"
.align 8
write_vec: .quad first,4,second,4
read_vec: .quad result,4,result+4,4
sockaddr: .short 1
.asciz "/tmp/orux-wayland-0"
sockaddr_end:
.align 4
request: .long 1,0x000c0000,2
ok: .ascii "NATIVE_ABI_OK: RAMZIP vectored I/O and Wayland sync\n"
ok_end:
bad: .ascii "NATIVE_ABI_FAIL\n"
bad_end:
.section .bss
.align 8
result: .skip 8
events: .skip 24
.section .note.GNU-stack,"",@progbits
