# Reclaimable socket queues

A socket description retains the existing 16 KiB queue size and the
existing descriptor limit. Queue storage is allocated for live descriptions
rather than embedded in every descriptor. The same physical page pool
already used by other kernel objects is used; a 32-queue emergency pool
supports small recovery guests. Pair creation reserves both buffers before
publishing descriptors, and failure returns without changing output FDs.
Last close returns and clears queue memory; non-graphical root exit
reclaims any orphan descriptions, while the existing graphical cleanup
order is retained. No protocol limits or sandbox checks were relaxed.

Both complete 32-bit and 64-bit kernels built with Rust 1.101.0, and
`make verify-native` passed. The x86-64 kernel BSS shrank from 76,791,808 to
68,931,584 bytes (7.50 MiB of static reservation removed). Total linked
text+data+BSS is about 70.0 MiB, not an actual measurement of LXQt idle RAM.

Actual QEMU 10.0.13 guest tests used the dynamically linked
`tests/socket-queue-guest.c`, the signed Debian glibc loader and libc, and
a disposable 8 KiB-cluster exFAT disk. At 1024 MiB the test repeatedly
opened 40 pairs and exercised full 16 KiB queues (stream, packet, pipe),
nonblocking backpressure, byte integrity, dup/fork, SCM_RIGHTS, and
eventfd. Peak 80 queues needed 1280 KiB from the shared pool; after each
root exit live queues returned to zero. At 192 MiB the eight-pair variant
used 256 KiB and returned to zero; at 96 MiB it used only the fallback.
The 96 MiB fallback exhaustion test filled 31 slots, rejected a two-slot
allocation with ENOMEM and unchanged output FDs, allocated the final
slot, then released two slots and successfully created a pair. Both
runs peaked at 32 and returned to zero. Inotify create notifications and
netlink reply handling were also exercised on the 96 and 192 MiB guests.

Existing actual guest regressions passed twice each: 40 mixed IPv4
sockets with fork/dup/reuse; 40 epoll groups; PTY canonical/raw, echo and
window size; blocking Unix recvmsg/sendmsg/accept timeouts (180/180/181
ms); and pipe/dup2/exec of actual signed Debian coreutils cat.
Real Wayland tests passed layer frame resize/release and foreign-window
manager hiding from ordinary clients, with two queues allocated then
released to zero. These are ABI/regression tests, not a completed LXQt
taskbar interaction test. The full graphical desktop must still be tested.
