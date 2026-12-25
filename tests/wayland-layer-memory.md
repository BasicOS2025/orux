# On-demand visible Wayland backing

The compositor previously reserved four full window frames plus a
three-screen contiguous layer pool, even with no guest graphical
clients. Keep one recovery window frame and a small 64 KiB layer
strip; allocate actual mapped layers and other windows from the
existing bounded physical pool. Each layer independently releases
its buffer on removal, so removing one no longer copies every
subsequent layer. Resizing allocates replacement backing before
releasing the old buffer and retains old content if allocation fails.
The logical aggregate layer limit and eight-window registry are unchanged.

x86-64 ui.o BSS decreased from 23,297,048 to 8,165,720 bytes
(15,131,328 bytes, about 14.4 MiB); linked kernel BSS is 82,034,688
bytes. This is a static reservation saving, not total LXQt idle RAM.

On a real graphical QEMU with 1024 MiB, two consecutive wire-client
runs displayed an actual 1024x768 colored background and panel.
The panel resized 28 to 104 to 28 logical pixels, screenshots
confirmed both colors and the changed region. Backing allocation
and release logs matched exactly: 20,976 KiB each across two layer
tests and an eight-window actual graphical test. The ninth window
was rejected by the prior compositor limit, and all dynamic
backing was released on disconnect. Both kernels and verify-native
passed. Full product LXQt/Chrome are distinct tests.
