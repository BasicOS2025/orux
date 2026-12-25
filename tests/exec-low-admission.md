# Low RAM application admission

A V134 real LXQt trace reported root free 200 MiB, an 11 MiB chosen exec
capacity, and a 128 MiB minimum for PCManFM-Qt. The equal-share heuristic
could falsely reject a launch even when the unreserved contiguous RAM could
fit its minimum. The new rule treats the equal share as a preference.
It admits only the full page-aligned executable minimum if it physically
fits while preserving the established root reserve.

Reproduce: run `make verify-native`. For the VM test, compile
`exec-low-admission-guest.c` as a static binary and
`exec-low-admission-child.c` as a dynamic x86-64 ELF. Install both under
`/usr/bin` in a separate test disk with compatible glibc. Run the supervisor
from the BasicOS console.

Actual same-disk QEMU results:
- V141, 320 MiB: 7 MiB capacity, minimum 128 MiB; exit 2.
- V143, 320 MiB: admitted 128 MiB, preserved root reserve 64 MiB, real child
  allocated and verified 8 MiB, supervisor exited 0.
- V143, 272 MiB: insufficient capacity, refused with exit 2 (no overcommit).

These are genuine guest process tests, not a claim that Chrome or real
LXQt is fully responsive at 320 MiB.
