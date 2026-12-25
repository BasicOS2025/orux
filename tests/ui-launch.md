# Bounded foreground launch credit

The guest input path grants a temporary credit to the verified live, unsealed LXQt
panel after an accepted left-button press. A direct child receives a separate
bounded credit through fork/exec; wrapper re-exec retains the original deadline,
but unrelated descendants do not inherit it. Normal peer rounds continue.
First accepted non-minimized toplevel pixels retire the credit. Both time and
retired-instruction limits prevent indefinite boosts. The log records actual
click, successful exec, Wayland connection, and first accepted frame.

Host policy: `make verify-native`.

The isolated integration fixture `ui-launch-guest.c` is not a replacement for
LXQt. Compile it as a dynamic Linux ELF and install only in an isolated test
disk as `/usr/bin/ui-launch-driver`, `/usr/bin/lxqt-panel`, and
`/usr/bin/ui-launch-window`, with compatible glibc. Boot the test disk
without desktop autostart, run the driver from the native console, and click
the displayed panel with actual VM mouse input. Verify all four milestone
markers, the visible green window, and exit status zero.

V141 independent 1024 MiB QEMU run: actual accepted click to exec 28 ms,
Wayland connection 96 ms, first accepted window 158 ms; guest and driver
exited zero. These are fixture timings, not a claim about the launch time of
genuine Qt, LXQt or Chrome. The real desktop requires its own end-to-end test.
