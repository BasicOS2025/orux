# Fresh Debian LXQt session reservation and status

In V152's 4096 MiB cloud QEMU with the fresh signed Debian package stage
and complete Qt font set, lxqt-session reached its Wayland connection but
its 128 MiB private arena had only 244 KiB free. QWaylandShmBuffer failed,
then the process attempted an invalid memory access and the desktop
returned to the recovery shell. The older local VirtualBox package stage
did boot on the same V152 kernel.

V153 restores the normal 144 MiB starting reservation specifically to
lxqt-session; other compact services remain at 128 MiB. These are
allocator reservations, not measured resident RAM. With the same 4096 MiB
QEMU stage and 8 KiB exFAT clusters, the real session launched the real
PCManFM-Qt, real LXQt panel, runner, PolicyKit and notifications; the panel
selected its actual wlroots backend and the desktop got the first genuine
Wayland layer frame at 421142 ms under cloud TCG. No early memory crash
occurred at the original failure point. Final both-surface boot and
taskbar repeat verification are separate.

The root supervisor also preserves the actual wait status for a signalled
session, instead of unconditionally shifting away the signal. Real
isolated guest tests with a test-only child executable: exit(7) returned
7; self SIGKILL returned 137 with the new supervisor versus 0 with the
old supervisor. The test executables are not part of the production
desktop.

Subsequent observation of the same run: the real wlroots panel and PCManFM
desktop both presented frames (lxqt-desktop-ready 856839 ms; 1971 controller
read commands and 954472 backend sectors). This is cloud TCG, not local
VirtualBox performance. A single actual Terminal dock press/release at
guest pointer (447,738) was delivered to LXQt panel pid 6; its Wayland
button queues drained in 35 and 53 ms. Window launch/activation itself
is still being tested, not yet claimed.
