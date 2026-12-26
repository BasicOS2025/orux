# Bounded optional LXQt boot scheduling

The real session manager still launches all modules. The existing 45 s
watchdog and one 15 s extension are unchanged. It releases the optional
LXQt runner and notification daemon even if the desktop cannot appear.
On release they now get normal 4096-instruction quanta while the real
PCManFM/panel critical path retains its 32768-instruction boot quanta.
The real foreground launch credit and normal post-desktop scheduling are
unchanged. This is bounded scheduling, not disabling or skipping apps.

Both freestanding kernels and `make verify-native` passed, including the
four boot/optional classification combinations and prior watchdog tests.
The experimental diagnostic profiler recorded per-process retired guest
instructions and TSC time inside scheduler process rounds (including
synchronous syscalls and emulation overhead). It is not a hardware CPU
performance counter and is not included in the production change.

Actual isolated QEMU q35/TCG tests used the same 4 GiB, 2 vCPU guest,
filesystem including real LXQt and World Clock, and profiler:

| Run | Desktop-ready wall time | Kernel ready | Live-process retired | Runner + notifications elapsed share |
|---|---:|---:|---:|---:|
| V180 prior | 1029.854 s | 1022.697 s | 1,301,231,576 | 21.67% |
| V181 candidate 1 | 848.532 s | 842.575 s | 1,059,550,886 | 6.40% |
| V181 candidate 2 | 777.254 s | 771.863 s | 1,059,220,885 | 6.71% |

The observed ready-wall time was 17.6% and 24.5% shorter respectively.
Panel, PCManFM, and session manager retired counts were similar in all
runs; optional work shifted out of startup. Both candidates quit cleanly.
The second was left active for another 180 s after the marker and its
actual graphical screenshot showed wallpaper, one LXQt top panel with
World Clock, and the original dock. Two additional Wayland clients
connected after readiness. Runner search and notification interactions
were not independently verified. The timings are cloud TCG measurements;
no 30-second or local/physical boot-time claim is made.
