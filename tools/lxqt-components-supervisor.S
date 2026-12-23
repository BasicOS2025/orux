/* SPDX-License-Identifier: GPL-2.0-only */
/* Component integration test: use the actual Debian LXQt desktop programs
 * with the native BasicOS compositor and genuine D-Bus session daemon.
 * This is not a replacement for the upstream lxqt-session manager. */
.section .text
.global _start
_start:
    lea apps(%rip),%r12
launch_next:
    mov (%r12),%rdi
    test %rdi,%rdi
    jz wait
    mov $57,%eax
    syscall
    test %rax,%rax
    js fail
    jz child
    add $8,%r12
    mov $35,%eax
    lea delay(%rip),%rdi
    xor %esi,%esi
    syscall
    jmp launch_next
child:
    mov (%r12),%rsi
    mov (%rsi),%rdi
    lea envp(%rip),%rdx
    mov $59,%eax
    syscall
fail:
    mov $1,%edi
    mov $60,%eax
    syscall
wait:
    mov $61,%eax
    mov $-1,%rdi
    lea status(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    jns wait
    xor %edi,%edi
    mov $60,%eax
    syscall
.section .rodata
dbus: .asciz "/usr/bin/dbus-daemon"
panel: .asciz "/usr/bin/lxqt-panel"
desktop_app: .asciz "/usr/bin/pcmanfm-qt"
runner: .asciz "/usr/bin/lxqt-runner"
notification: .asciz "/usr/bin/lxqt-notificationd"
policy: .asciz "/usr/bin/lxqt-policykit-agent"
globalkeys: .asciz "/usr/bin/lxqt-globalkeysd"
session_flag: .asciz "--session"
nofork: .asciz "--nofork"
address_arg: .asciz "--address=unix:path=/tmp/basicos-session-bus"
nopid: .asciz "--nopidfile"
print_address: .asciz "--print-address"
desktop_flag: .asciz "--desktop"
profile: .asciz "--profile=lxqt"
wallpaper: .asciz "--set-wallpaper=/usr/share/backgrounds/basicos/coast.jpg"
wallmode: .asciz "--wallpaper-mode=zoom"
path: .asciz "PATH=/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin"
home: .asciz "HOME=/tmp"
lang: .asciz "LANG=C.UTF-8"
wayland: .asciz "WAYLAND_DISPLAY=/tmp/orux-wayland-0"
qpa: .asciz "QT_QPA_PLATFORM=wayland"
plugins: .asciz "QT_PLUGIN_PATH=/usr/lib/x86_64-linux-gnu/qt6/plugins"
platform: .asciz "QT_QPA_PLATFORM_PLUGIN_PATH=/usr/lib/x86_64-linux-gnu/qt6/plugins/platforms"
session_type: .asciz "XDG_SESSION_TYPE=wayland"
desktop: .asciz "XDG_CURRENT_DESKTOP=LXQt"
config: .asciz "XDG_CONFIG_DIRS=/etc/xdg"
data: .asciz "XDG_DATA_DIRS=/usr/local/share:/usr/share"
runtime: .asciz "XDG_RUNTIME_DIR=/tmp/orux-runtime"
bus_address: .asciz "DBUS_SESSION_BUS_ADDRESS=unix:path=/tmp/basicos-session-bus"
theme: .asciz "QT_QPA_PLATFORMTHEME=lxqt"
menu_prefix: .asciz "XDG_MENU_PREFIX=lxqt-"
.section .data
.balign 8
apps: .quad bus_argv,desktop_argv,panel_argv,notification_argv,runner_argv,policy_argv,globalkeys_argv,0
bus_argv: .quad dbus,session_flag,nofork,address_arg,nopid,print_address,0
desktop_argv: .quad desktop_app,desktop_flag,profile,wallpaper,wallmode,0
panel_argv: .quad panel,0
notification_argv: .quad notification,0
runner_argv: .quad runner,0
policy_argv: .quad policy,0
globalkeys_argv: .quad globalkeys,0
envp: .quad path,home,lang,wayland,qpa,plugins,platform,session_type,desktop,config,data,runtime,bus_address,theme,menu_prefix,0
delay: .quad 1,0
status: .long 0
