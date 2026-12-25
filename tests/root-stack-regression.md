# Root interpreter stack regression (V152)

The freestanding x86-64 kernel reserves a 256 KiB bootstrap stack immediately above its identity-map page tables. A high-memory real LXQt boot with V150 reproducibly reset while running a guest vector load; both emulated PCnet and E1000 produced the same page fault and triple fault. QEMU exception and stopped-machine memory inspection showed RSP below the stack bottom and zeroed entries in the affected page directory. This was not a network-driver failure.

## Reproduction and fix

- QEMU q35/TCG, 4096 MiB, real Debian LXQt stage: V150 entered real dbus-daemon/lxqt-session, then page fault at kernel memcpy (RIP 0x100ba0, saved caller guest_vector_transfer, CR2 0x17e4556d0). RSP 0x4023358 was below the bootstrap stack bottom 0x402a000.
- GCC -fstack-usage: execute_source alone reserved 256848 bytes. The nested interpreter adds a 14752-byte frame, and other calls also need space.
- The root invocation now has a single explicitly reset, non-reentrant static VM object. Its active root and executable reference are cleared at teardown. The compiler rejects exec.c frames above 32768 bytes on both architectures.
- Actual audited execute_source frames: x86-64 1056 bytes; i386 1024 bytes. Both audited objects match the objects linked into production; full i386/x86-64 kernel builds and make verify-native pass.

## Actual local VirtualBox result

The original test disk was retained, V152 was booted with 4096 MiB, eight configured vCPUs and the existing VirtualBox Am79C973 NAT adapter. The native PCnet driver initialized. Real LXQt/Wayland first graphical frame at 38229 ms; desktop + panel ready at 47200 ms, 1621 storage controller read commands, 820500 backend sectors. The new GUI remained visible in the actual VirtualBox window and did not reproduce the early reset. This is one local boot, not proof of 30-second startup, repeated taskbar launches or Chrome web rendering.

V152 kernel SHA256: 301aeb319a5e4880f8e69179a72f226bd3753f6ccdc5a5bb33775e82d76d57c3

Production ISO SHA256: 3489f9a39b92310866f50a19d0476765e6ed835195d738de199e9797d26fb624

The fresh signed Debian/Qt cloud stage separately encountered a 128 MiB lxqt-session private-arena allocation failure after the original stack fault was eliminated. The local stage successfully booted. Address that distinct memory-admission issue independently; do not count a recovery shell as a desktop.
