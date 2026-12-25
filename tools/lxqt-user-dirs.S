/* SPDX-License-Identifier: GPL-2.0-only */
/* Seed the real LXQt session's XDG desktop location before Qt/GIO read it.
 * HOME=/tmp is the native compatibility session's existing boot-local home.
 * Never replace an existing user-dirs file, even on later launches. */
.section .text
.global basicos_lxqt_user_dirs
.type basicos_lxqt_user_dirs,@function
basicos_lxqt_user_dirs:
    push %r12
    push %r13
    push %r14
    lea configdir(%rip),%rdi
    mov $0700,%esi
    call ensure_dir
    test %rax,%rax
    js out
    lea desktopdir(%rip),%rdi
    mov $0755,%esi
    call ensure_dir
    test %rax,%rax
    js out
    lea dirsfile(%rip),%rdi
    mov $0x800c1,%esi  /* WRONLY | CREAT | EXCL | CLOEXEC */
    mov $0600,%edx
    mov $2,%eax
    syscall
    cmp $-17,%rax
    je existing
    test %rax,%rax
    js out
    mov %rax,%r12
    lea defaults(%rip),%r13
    mov $defaults_end-defaults,%r14d
write_more:
    mov $1,%eax
    mov %r12,%rdi
    mov %r13,%rsi
    mov %r14,%rdx
    syscall
    cmp $-4,%rax
    je write_more
    test %rax,%rax
    jle incomplete
    add %rax,%r13
    sub %rax,%r14
    jnz write_more
    mov $3,%eax
    mov %r12,%rdi
    syscall
    jmp out
incomplete:
    mov $3,%eax
    mov %r12,%rdi
    syscall
    mov $87,%eax
    lea dirsfile(%rip),%rdi
    syscall
    mov $-5,%rax
    jmp out
existing:
    /* An existing readable regular config is the user's choice. Never
       follow a symlink or report a directory as a usable configuration. */
    lea dirsfile(%rip),%rdi
    mov $0xa0000,%esi /* RDONLY | NOFOLLOW | CLOEXEC */
    xor %edx,%edx
    mov $2,%eax
    syscall
    test %rax,%rax
    js out
    mov %rax,%r12
    sub $144,%rsp
    mov $5,%eax
    mov %r12,%rdi
    mov %rsp,%rsi
    syscall
    test %rax,%rax
    js stat_done
    mov 24(%rsp),%eax
    and $0170000,%eax
    cmp $0100000,%eax
    je regular
    mov $-22,%rax
    jmp stat_done
regular:
    xor %eax,%eax
stat_done:
    mov %rax,%r14
    add $144,%rsp
    mov $3,%eax
    mov %r12,%rdi
    syscall
    mov %r14,%rax
out:
    pop %r14
    pop %r13
    pop %r12
    ret
ensure_dir:
    mov %rdi,%r13
    mov $83,%eax
    syscall
    cmp $-17,%rax
    je check_dir
    test %rax,%rax
    js dir_done
check_dir:
    mov $2,%eax
    mov %r13,%rdi
    mov $0x90000,%esi /* RDONLY | DIRECTORY | CLOEXEC */
    xor %edx,%edx
    syscall
    test %rax,%rax
    js dir_done
    mov %rax,%rdi
    mov $3,%eax
    syscall
dir_done:
    ret
.size basicos_lxqt_user_dirs,.-basicos_lxqt_user_dirs
.section .rodata
configdir: .asciz "/tmp/.config"
desktopdir: .asciz "/tmp/Desktop"
dirsfile: .asciz "/tmp/.config/user-dirs.dirs"
defaults: .ascii "XDG_DESKTOP_DIR=\"$HOME/Desktop\"\n"
defaults_end:
.section .note.GNU-stack,"",@progbits
