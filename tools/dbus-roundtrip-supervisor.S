/* SPDX-License-Identifier: GPL-2.0-only */
/* Execute two actual D-Bus ListNames calls against the real session daemon. */
.section .text
.global _start
_start:
    mov $57,%eax
    syscall
    test %rax,%rax
    js fail
    jz bus
    mov $35,%eax
    lea delay(%rip),%rdi
    xor %esi,%esi
    syscall
    mov $57,%eax
    syscall
    test %rax,%rax
    js fail
    jz client
    mov %rax,%r12
    mov $57,%eax
    syscall
    test %rax,%rax
    js fail
    jz client
    mov %rax,%r13
    mov %r12,%rdi
    call waitpid
    mov %r13,%rdi
    call waitpid
    mov $1,%eax
    mov $1,%edi
    lea ok(%rip),%rsi
    mov $ok_end-ok,%edx
    syscall
    xor %edi,%edi
    jmp finish
waitpid:
    mov $61,%eax
    lea status(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    js fail
    cmpl $0,status(%rip)
    jne fail
    ret
bus:
    lea daemon(%rip),%rdi
    lea bus_argv(%rip),%rsi
    jmp execute
client:
    lea send(%rip),%rdi
    lea client_argv(%rip),%rsi
execute:
    lea envp(%rip),%rdx
    mov $59,%eax
    syscall
fail:
    mov $1,%edi
finish:
    mov $60,%eax
    syscall
.section .rodata
daemon: .asciz "/usr/bin/dbus-daemon"
send: .asciz "/usr/bin/dbus-send"
session: .asciz "--session"
nofork: .asciz "--nofork"
address: .asciz "--address=unix:path=/tmp/basicos-dbus-probe"
nopid: .asciz "--nopidfile"
print_addr: .asciz "--print-address"
reply: .asciz "--print-reply"
dest: .asciz "--dest=org.freedesktop.DBus"
object: .asciz "/org/freedesktop/DBus"
method: .asciz "org.freedesktop.DBus.ListNames"
env: .asciz "DBUS_SESSION_BUS_ADDRESS=unix:path=/tmp/basicos-dbus-probe"
home: .asciz "HOME=/tmp"
ok: .ascii "DBUS_TWO_CLIENTS_OK\n"
ok_end:
.section .data
.balign 8
bus_argv: .quad daemon,session,nofork,address,nopid,print_addr,0
client_argv: .quad send,session,reply,dest,object,method,0
envp: .quad env,home,0
delay: .quad 1,0
status: .long 0
