# Foreground input through a message pump and a renderer

The full V187 Chrome VM presented an actual window but, even after
keyboard data had reached the browser, the frame remained stale.
Socket queue drain alone is not an end-to-end rendering measurement.
The earlier UI fixture had directly painted in the input reader;
it did not measure a separate message-pump thread and CPU-loaded renderer.

This test creates a genuine Wayland red window, 20 competing
application threads, a separate renderer process with 8 competing
threads, and 3 independent TCP processes consuming verified 4096-byte
records. The host waits for all three traffic processes and an actual
red framebuffer, focuses the surface, then sends an actual virtual A
key. The Wayland reader wakes a message-pump worker through a real
pthread condition/futex or eventfd. That worker sends a real AF_UNIX
request to the renderer, which computes a deterministic 500,000-round
digest and replies; only the correct reply permits a green frame.
Measure the real framebuffer change, not merely serial output. Check
all three TCP participants, their data integrity, child exit status,
and RAMZIP_OK. The guest must return exit code 0.

## Reproduce

Build a disposable, bootable test exFAT system disk using the standard
BasicOS disk-image tool, with real glibc and loader, without replacing the
production LXQt profile. Install the fixture at /apps/ui-ipc.elf:

```sh
gcc -O2 -Wall -Wextra -Werror -pthread tests/ui-ipc-load-guest.c -o ui-ipc.elf
# Alternatively use -DUI_IPC_EVENTFD for the message-pump variant.
# For excluded variants add -DUI_IPC_EVENTFD_MULTI or
# -DUI_IPC_EVENTFD_SEMAPHORE alongside -DUI_IPC_EVENTFD.
python3 tests/ui-ipc-load-timing.py BasicOS.iso system.img trial     --output results
```

The harness uses QEMU TCG, two virtual CPUs, 2 GiB, a local test socket,
and an actual emulated USB tablet/keyboard. Pass --qemu and --bios-dir
if using nonstandard QEMU locations. It captures the real guest
framebuffer and bounded fixture metadata only; it neither captures
packets nor uses browser credentials or a public website.

## Bounded foreground causal response

Keep the existing short foreground-input priority for its verified
Wayland socket owner. Actual consumption of a real input batch can
create one finite allowance (2048 scheduling decisions / 64 process
rounds, expiring after 5 seconds). When that reader wakes one actual
runnable futex waiter and subsequently blocks, the same remaining
allowance can follow the waiter. The ordinary process scheduler still
gives peers their turns, and the credited thread gives a regular
runnable thread a turn at 64-decision boundaries. A later real
foreground input can prefer its reader without cloning the live
allowance.

Ordinary AF_UNIX messages can debit part of the remaining priority and
transfer it once, on actual consumption by a compatible receiver in the
same effective UID, user namespace and session. Mixed sender queues drop
the hint. A real same-process eventfd empty-to-ready transition can
debit thread allowance, not new process rounds; coalesced or semaphore
counters and cross-process reads cannot redeem that hint. Fork and exec
do not inherit the UI transaction; original age is retained across
handoffs. Credential checks, sandbox policy, TLS trust and elapsed real
time remain unchanged. No credit arises from a guest's arbitrary
message alone.

## Results: isolated real VM, not Google rendering

| Test | Host key-to-green seconds |
| --- | ---: |
| V186 condition/futex | 32.052 |
| V187 condition/futex | 27.956 |
| V187 eventfd | 24.404 |
| Intermediate candidate, no UI eventfd transfer | 33.183 |
| Final candidate condition/futex, runs 1/2 | 2.393 / 2.372 |
| Final candidate eventfd, runs 1/2 | 2.903 / 2.806 |
| Final candidate coalesced eventfd (excluded) | 32.825 |
| Final candidate semaphore eventfd (excluded) | 29.950 |

The same renderer returned bb784ce58c98a0f0 in every successful trial.
Final condition/futex candidate was approximately 11.7 times faster
than V187 in this fixture; eventfd approximately 8.6 times faster.
Background traffic continued: all three processes verified at least one
complete record during each short final run, vs eight in each longer
baseline; the fixture does not establish production network throughput or prove
the full Chrome/Google path. The coalesced and semaphore variants
retained the normal rendering schedule and correct digest/exit.

Both x86 freestanding kernels built and make verify-native passed.
The real separate-process 8-thread certificate worker also verified
the valid chain, hostname and TLS1.3 X25519MLKEM768, host handshake
19.941 s with unchanged 30 s deadline, exact PING/PONG and guest exit 0.
Wrong hostname still failed with X509 error 62 and the actual server
received a bad-certificate alert.

The ordinary, coalesced and cross-process network eventfd regression
fixtures returned the expected 366793d79157e750 hash and exit 0
(guest handoff gaps 1777, 13992, 14390 ms respectively).

The checked-in portable harness itself reproduced the eventfd case at
2.612 seconds, with 476030 green framebuffer pixels, three verified
traffic connections and exit 0. Existing direct Wayland-input plus
network-response regression produced an actual green frame in 0.464
seconds with correct host D and RAMZIP_OK. The final exact boot ISO
also booted the native recovery shell at 72 MiB (kernel/module estimate
61436 KiB, RAMZIP_OK); this is not a claim that LXQt or Chrome fits in
64 MiB.
