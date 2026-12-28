# Real two-process native Wayland frame transport

This disposable fixture exercises the native window transport without a browser,
codec, audio, or an Internet endpoint. A scheduled ELF parent and a separately
scheduled producer share an 800×450 XRGB memfd. The producer writes twelve
alternating original synthetic colors and a moving stripe, and the parent checks
both sample pixels, attaches the buffer to a genuine Wayland toplevel, and waits
for frame callback and buffer release before allowing the producer to reuse it.
The outer fork/exec deliberately uses the existing scheduled ELF process path;
the root pre-exec scratch fork is synchronous and is not a general concurrent
producer/consumer process. The fixture leaves that architecture unchanged.

Build the guest program with ordinary x86-64 glibc:

```sh
gcc -O2 -Wall -Wextra -Werror tests/wayland-frame-transport-guest.c -o frame-transport.elf
# Optional scalar per-pixel producer instead of the existing REP STOSD path:
gcc -O2 -Wall -Wextra -Werror -DFRAME_TRANSPORT_SCALAR tests/wayland-frame-transport-guest.c -o frame-transport.elf
```

Install the binary as `/apps/frame-transport.elf` in a disposable BasicOS
exFAT test image with the genuine loader and libc. Run it from the recovery
shell with `run /apps/frame-transport.elf`. Check all twelve `FRAME_TRANSPORT_READY`
records, `FRAME_TRANSPORT_FIXTURE_OK` and exit 0. Capture the actual frame at
record 1 and record 12; the central window changes from red to green with the
moving contrasting stripe. This proves neither VP9 decoding nor Chrome or
YouTube playback. The bulk producer is a fixture optimization, not a new
kernel change; the compositor's ordinary nearest-neighbor frame ingress
optimization is tested separately by `tests/ui-scale.c` for exact BGRA,
stride, alpha, force, unchanged and changed-output behavior.
