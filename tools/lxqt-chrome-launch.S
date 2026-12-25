/* SPDX-License-Identifier: GPL-2.0-only */
/* Real native ELF launcher for Chrome in the LXQt Wayland session.
   Qt 5 plugin paths must not inherit LXQt's Qt 6 plugin paths. */
.section .text
.global _start
_start:
    /* Hold a real process-owned writable byte-range lock until the
       browser exits. Repeated panel launches must not spawn duplicates. */
    mov $2,%eax
    lea lockpath(%rip),%rdi
    mov $0x42,%esi
    mov $0600,%edx
    syscall
    test %rax,%rax
    js error_exit
    mov %rax,%r12
    mov $72,%eax
    mov %r12,%rdi
    mov $6,%esi
    lea lockrec(%rip),%rdx
    syscall
    cmp $-11,%rax
    je already
    cmp $-13,%rax
    je already
    test %rax,%rax
    jne error_exit
    mov $57,%eax
    syscall
    test %rax,%rax
    js error_exit
    jz browser
    mov %rax,%rdi
    mov $61,%eax
    lea status(%rip),%rsi
    xor %edx,%edx
    xor %r10d,%r10d
    syscall
    test %rax,%rax
    js error_exit
    mov status(%rip),%r13d
    mov $3,%eax
    mov %r12,%rdi
    syscall
    mov %r13d,%edi
    shr $8,%edi
    jmp finish
browser:
    mov $3,%eax
    mov %r12,%rdi
    syscall
    mov $59,%eax
    lea chrome(%rip),%rdi
    lea argv(%rip),%rsi
    lea envp(%rip),%rdx
    syscall
error_exit:
    mov $1,%eax
    mov $2,%edi
    lea error(%rip),%rsi
    mov $error_end-error,%edx
    syscall
    mov $127,%edi
    jmp finish
already:
    mov $3,%eax
    mov %r12,%rdi
    syscall
    xor %edi,%edi
finish:
    mov $231,%eax
    syscall
.section .rodata
lockpath:.asciz "/tmp/basicos-chrome-launch.lock"
chrome:.asciz "/opt/google/chrome/chrome"
ui:.asciz "--ui-toolkit=qt"
qt:.asciz "--qt-version=5"
ozone:.asciz "--ozone-platform=wayland"
gpu:.asciz "--disable-gpu"
shm:.asciz "--disable-dev-shm-usage"
background:.asciz "--disable-background-networking"
update:.asciz "--disable-component-update"
first:.asciz "--no-first-run"
noapps:.asciz "--disable-default-apps"
limit:.asciz "--renderer-process-limit=1"
site:.asciz "--site-per-process"
/* Speculative spare renderer is optional, not site isolation. */
spare:.asciz "--disable-features=SpareRendererForSitePerProcess,OptimizationHints,MediaRouter,OptimizationGuideOnDeviceModel,WebUIOmniboxFullPopup"
quic:.asciz "--disable-quic"
timeout:.asciz "--ipc-connection-timeout=1800"
logging:.asciz "--enable-logging=stderr"
/* Do not start a timed web request before the first real browser surface. */
url:.asciz "about:blank"
path:.asciz "PATH=/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin"
home:.asciz "HOME=/tmp"
lang:.asciz "LANG=C.UTF-8"
wayland:.asciz "WAYLAND_DISPLAY=/tmp/orux-wayland-0"
qpa:.asciz "QT_QPA_PLATFORM=wayland"
plugins:.asciz "QT_PLUGIN_PATH=/usr/lib/x86_64-linux-gnu/qt5/plugins"
platform:.asciz "QT_QPA_PLATFORM_PLUGIN_PATH=/usr/lib/x86_64-linux-gnu/qt5/plugins/platforms"
session_type:.asciz "XDG_SESSION_TYPE=wayland"
desktop:.asciz "XDG_CURRENT_DESKTOP=LXQt"
config:.asciz "XDG_CONFIG_DIRS=/etc/xdg"
data:.asciz "XDG_DATA_DIRS=/usr/local/share:/usr/share"
runtime:.asciz "XDG_RUNTIME_DIR=/tmp/orux-runtime"
bus:.asciz "DBUS_SESSION_BUS_ADDRESS=unix:path=/tmp/basicos-session-bus"
fontfile:.asciz "FONTCONFIG_FILE=/etc/fonts/fonts.conf"
fontpath:.asciz "FONTCONFIG_PATH=/etc/fonts"
cursor_theme:.asciz "XCURSOR_THEME=Adwaita"
cursor_size:.asciz "XCURSOR_SIZE=24"
cursor_path:.asciz "XCURSOR_PATH=/usr/share/icons"
fontdir:.asciz "QT_QPA_FONTDIR=/usr/share/fonts"
error:.ascii "BasicOS LXQt: Chrome exec failed\n"
error_end:
.section .data
.balign 8
lockrec:.short 1,0
.long 0
.quad 0,0
.long 0,0
status:.long 0
.balign 8
argv:.quad chrome,ui,qt,ozone,gpu,shm,background,update,first,noapps,limit,site,spare,quic,timeout,logging,url,0
envp:.quad path,home,lang,wayland,qpa,plugins,platform,session_type,desktop,config,data,runtime,bus,fontfile,fontpath,cursor_theme,cursor_size,cursor_path,fontdir,0
.section .note.GNU-stack,"",@progbits

