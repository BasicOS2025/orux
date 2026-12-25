/* SPDX-License-Identifier: GPL-2.0-only */
/* Native BasicOS root process runs the actual Debian D-Bus daemon and
 * LXQt session on the native Wayland compositor. No Linux kernel. */
.section .text
.global _start
_start:
    call basicos_lxqt_user_dirs
    test %rax,%rax
    js profile_warning
    lea profile_ready(%rip),%rsi
    mov $profile_ready_end-profile_ready,%edx
    mov $1,%edi
    jmp profile_report
profile_warning:
    lea profile_error(%rip),%rsi
    mov $profile_error_end-profile_error,%edx
    mov $2,%edi
profile_report:
    mov $1,%eax
    syscall
    mov $57,%eax
    syscall
    test %rax,%rax
    js fail
    jz bus
    mov %rax,%r12
    mov $35,%eax
    lea delay(%rip),%rdi
    xor %esi,%esi
    syscall
    mov $57,%eax
    syscall
    test %rax,%rax
    js fail
    jz session
    mov %rax,%r13
    mov $61,%eax
    mov %r13,%rdi
    lea status(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    js fail
    mov status(%rip),%edi
    mov %edi,%eax
    and $127,%eax
    /* waitpid returns the actual terminating signal in the low seven
       bits. Do not misreport a crashed desktop session as exit zero. */
    jz session_exited
    lea 128(%rax),%edi
    jmp finish
session_exited:
    shr $8,%edi
    jmp finish
bus:
    lea dbus(%rip),%rdi
    lea bus_argv(%rip),%rsi
    lea envp(%rip),%rdx
    jmp start
session:
    lea lxqt(%rip),%rdi
    lea session_argv(%rip),%rsi
    lea envp(%rip),%rdx
start:
    mov $59,%eax
    syscall
fail:
    mov $1,%edi
finish:
    mov $60,%eax
    syscall
.section .rodata
profile_ready: .ascii "BASICOS_LXQT_XDG_USER_DIRS_READY\n"
profile_ready_end:
profile_error: .ascii "BasicOS: LXQt XDG user directories unavailable\n"
profile_error_end:
dbus: .asciz "/usr/bin/dbus-daemon"
lxqt: .asciz "/usr/bin/lxqt-session"
session_flag: .asciz "--session"
nofork: .asciz "--nofork"
address_arg: .asciz "--address=unix:path=/tmp/basicos-session-bus"
nopid: .asciz "--nopidfile"
print_address: .asciz "--print-address"
path: .asciz "PATH=/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin"
home: .asciz "HOME=/tmp"
shell: .asciz "SHELL=/bin/sh"
lang: .asciz "LANG=C.UTF-8"
wayland: .asciz "WAYLAND_DISPLAY=/tmp/orux-wayland-0"
qpa: .asciz "QT_QPA_PLATFORM=wayland"
plugins: .asciz "QT_PLUGIN_PATH=/usr/lib/x86_64-linux-gnu/qt6/plugins"
platform: .asciz "QT_QPA_PLATFORM_PLUGIN_PATH=/usr/lib/x86_64-linux-gnu/qt6/plugins/platforms"
session_type: .asciz "XDG_SESSION_TYPE=wayland"
desktop: .asciz "XDG_CURRENT_DESKTOP=LXQt"
config: .asciz "XDG_CONFIG_DIRS=/etc/xdg"
config_home: .asciz "XDG_CONFIG_HOME=/tmp/.config"
data: .asciz "XDG_DATA_DIRS=/usr/local/share:/usr/share"
runtime: .asciz "XDG_RUNTIME_DIR=/tmp/orux-runtime"
bus_address: .asciz "DBUS_SESSION_BUS_ADDRESS=unix:path=/tmp/basicos-session-bus"
theme: .asciz "QT_QPA_PLATFORMTHEME=lxqt"
menu_prefix: .asciz "XDG_MENU_PREFIX=lxqt-"
cursor_theme: .asciz "XCURSOR_THEME=Adwaita"
cursor_size: .asciz "XCURSOR_SIZE=24"
cursor_path: .asciz "XCURSOR_PATH=/usr/share/icons"
fontfile: .asciz "FONTCONFIG_FILE=/etc/fonts/fonts.conf"
fontpath: .asciz "FONTCONFIG_PATH=/etc/fonts"
fontdir: .asciz "QT_QPA_FONTDIR=/usr/share/fonts"
.section .data
.balign 8
bus_argv: .quad dbus,session_flag,nofork,address_arg,nopid,print_address,0
session_argv: .quad lxqt,0
envp: .quad path,home,shell,lang,wayland,qpa,plugins,platform,session_type,desktop,config,config_home,data,runtime,bus_address,theme,menu_prefix,cursor_theme,cursor_size,cursor_path,fontfile,fontpath,fontdir,0
delay: .quad 1,0
status: .long 0
