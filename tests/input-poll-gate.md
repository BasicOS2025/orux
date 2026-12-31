# Bounded hardware input polling after LXQt startup

The original boot-only poll limit did not cover ordinary browser execution.
In a real local 5 GiB VirtualBox BasicOS guest, Chrome startup generated
232,860 to 292,639 input polling calls per 15 seconds. A diagnostic-only
TSC profiler measured 56.8%–68.9% of interval time in input polling, rising
to 71.9% in later startup samples. These are elapsed cycle shares, not
hardware performance counters or application CPU-time accounting.
The input polling rate was not a bottleneck in the separate cloud TCG
compute fixture, which is why the real VM measurement was necessary.

Retain the existing 4 ms poll interval while the LXQt boot screen is
active; when interactive, allow actual hardware polling once per 1 ms.
The gate permits a poll immediately on a boot-state transition and falls
back to ordinary polling if the guest clock is unavailable. The serial
Ctrl+C recovery, bounded PS/2 burst drain, USB and VirtualBox mouse
handling remain the same; no event data are filtered or removed. The
gate does not delay unrelated transport or syscall progress. The
profiler is not included in the production change.

The same local VM, RAM size and desktop produced these diagnostic
observations (host load can vary):
* V194 Chrome first visible window after about 14–15 minutes in the
  prior production runs, and still no window after about 8 minutes in
  the diagnostic run.
* Gated diagnostic V195 Chrome first visible within 197 seconds of
  the dock click; input polling elapsed shares during six startup
  samples were 4.0%–5.6% and about 10% in a later mostly idle sample.
* Gated diagnostic V195 loaded the actual Google homepage on the first
  navigation within 112 seconds of address entry. No refresh was needed.
  A later YouTube address-entry attempt did not produce a confirmed
  YouTube page or playback before the test deadline.

The pure gate unit verifies repeated calls, boot and interactive
cadences, transition, clock unavailable, and overflow behavior.
The existing real Wayland input/IPC eventfd fixture under QEMU TCG
produced the real green frame with exact pixels and three successful
TCP participants in baseline and gated diagnostic runs (4.633s and
4.587s key-to-frame; no material speedup claimed for this cloud fixture).
The actual 24-idle-thread fixture also completed with correct wakes.

The exact non-profiled V195 candidate compiled both kernels and passed
`make verify-native`. In the actual QEMU framebuffer fixture, the
production kernel also passed (4.762s key-to-green, 476030 green pixels,
three verified TCP participants, RAMZIP_OK, and clean exit).
All 24 normal simultaneous TCP lifecycle connections passed. Verified
TLS 1.3 PING/PONG completed with correct hostname; the wrong hostname
was rejected with X509 error 62 and a peer bad-certificate alert.
No Chrome sandbox, certificate verification or security policy was
changed. Google search and YouTube playback still require end-to-end
verification on the non-profiled production build.
