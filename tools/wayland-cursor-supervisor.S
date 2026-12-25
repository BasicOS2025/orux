.section .text
.global _start
_start:
 mov $57,%eax
 syscall
 test %rax,%rax
 js fail
 jz child
 mov %rax,%rdi
 mov $61,%eax
 lea status(%rip),%rsi
 xor %edx,%edx
 xor %r10d,%r10d
 syscall
 test %rax,%rax
 js fail
 mov status(%rip),%edi
 shr $8,%edi
 jmp done
child:
 mov $59,%eax
 lea target(%rip),%rdi
 lea argv(%rip),%rsi
 lea envp(%rip),%rdx
 syscall
fail: mov $1,%edi
done:mov $231,%eax
 syscall
.section .rodata
target:.asciz "/apps/wayland-cursor.elf"
lang:.asciz "LANG=C.UTF-8"
home:.asciz "HOME=/tmp"
wayland:.asciz "WAYLAND_DISPLAY=/tmp/orux-wayland-0"
xcursor:.asciz "XCURSOR_PATH=/usr/share/icons"
runtime:.asciz "XDG_RUNTIME_DIR=/tmp/orux-runtime"
.section .data
argv:.quad target,0
envp:.quad lang,home,wayland,xcursor,runtime,0
status:.long 0
.section .note.GNU-stack,"",@progbits
