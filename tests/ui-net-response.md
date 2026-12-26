# Foreground Wayland input competing with TCP response work

An actual Chrome keyboard event in the V184 local VM took 48 seconds
to drain. The previous process-only foreground boost did not preempt
a long network-thread response credit inside the same process. Record
the last real Wayland socket reader, validate the live socket owner,
and give that specific runnable thread a bounded short foreground
slice when actual input arrives. A descriptor retry can wake early
and test its original syscall; futexes and ordinary sleeps cannot be
awakened by this path. Foreground credit takes precedence over network
credit only while the validated reader can run. All ordinary network
credit, transport and certificate behavior remains intact. Keep the
oldest pending input timestamp and include later appended input bytes.

## Real guest reproduction

Compile ui-net-response-guest.c with gcc -O2 -pthread, alongside
wayland-foreign-guest.c. Place the ELF as /apps/ui-net-response.elf in
the isolated test filesystem with guest glibc and loader. Host
loopback port 38185 sends 4096 bytes of (i*17+9)&255 on receiving R,
then expects D after the guest has painted and joined its workers.

The isolated Linux ELF creates a real Wayland red SHM window with
a keyboard seat, 20 busy threads, and a TCP thread. Once the
actual network record is consumed and the TCP thread is doing
bounded-credit processing, focus the visible red surface and send
an actual A virtual keyboard event. Verify green pixels on the
real framebuffer, all network bytes, host D reply, guest exit 0
and RAMZIP_OK. Never substitute serial input for the keyboard.

Three alternating actual QEMU TCG 1 GiB runs with the same full
cloud test concurrently running:

| V184 key-to-green seconds | V185 key-to-green seconds |
|---:|---:|
| 4.972 | 0.153 |
| 4.724 | 0.133 |
| 5.419 | 0.184 |

Median 4.972 -> 0.153 seconds; every run showed actual red and then
green pixels, correct network data and exit 0. Both freestanding
kernels and make verify-native passed. This is a reproducible
input-versus-network scheduling fixture, not proof of complete
Chrome network or Google page rendering.
