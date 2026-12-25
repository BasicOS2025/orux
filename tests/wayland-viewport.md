# Native SHM viewport regression

BasicOS's bounded native Wayland compositor exposes `wp_viewporter` version 1
when its backing allocator is enabled. Source coordinates are 24.8 fixed point
after buffer scale; normal transform is currently the supported transform.
Source/destination state is committed with the surface, including synchronized
subsurfaces. The compositor owns the last committed pixels, so a viewport-only
commit works even if the client released/destroyed the previous buffer or
subsequently wrote different bytes to it. A synchronized child's committed copy
is separate from both its displayed pixels and newer pending attaches.

The native compositor still uses its existing fixed output/window geometry
policy. The viewport source is sampled into the actual output cache, with
premultiplied-alpha interpolation and clamping to the source rectangle. The
implementation is for SHM buffers, not DMA-BUF, GPU acceleration or arbitrary
buffer transforms. Total retained viewport snapshots are bounded at 64 MiB
across all live connections; an exhausted budget reports a fatal no-memory
protocol error rather than displaying invented content. Connection and surface
destruction release their retained storage. The native compositor's existing
protocol limits still apply.

`make verify-native` checks geometry, fractional source crops, late viewport
creation, commit-only changes after buffer destruction, ordinary Wayland
regressions, synchronized child pending state and committed buffer lifetime,
invalid source/destination/duplicate objects and allocator exhaustion.

For an actual guest run, compile the disposable client:

```
gcc -O2 -static -Wall -Wextra -Werror tests/wayland-viewport-guest.c -o viewport-test
```

Place it on an isolated BasicOS test disk at `/usr/bin/viewport-test`, boot the
real native kernel and run `run /usr/bin/viewport-test` from the recovery shell.
Capture the actual VM display after each `BASICOS_VIEWPORT_*_READY` line:

- RED: the entire rendered window body is red.
- GREEN: the same body turns green with no new client buffer attach.
- RESET: left half red, right half green, even though the original client buffer
  has been overwritten blue.
- BLUE: a synchronized 200×150 child at (100,100) is blue despite its committed
  buffer proxy being destroyed and a newer yellow attach being pending.
- YELLOW: the child becomes yellow only after its new commit is applied by the
  parent.

Require `Wayland SHM frame ready (toplevel)` and `BASICOS_VIEWPORT_GUEST_OK`,
exit code zero and matching window-backing release lines. Sample screenshot
pixels within each body/child, not just guest markers. These are real guest
compositor tests; they are not a Chromium launch or a web playback claim.

## Actual backing rejection

The production callback explicitly reports whether the real UI backing accepted
an update. A failed cache insertion no longer marks a new window mapped or
reports a successful SHM frame. On resource exhaustion the compositor sends a
fatal no-memory error and returns the existing EPROTO result; closing the
connection releases both visible and retained content.

Compile `tests/wayland-backing-guest.c` statically, install it on a disposable
BasicOS test disk as `/usr/bin/backing-test`, and run it in the native recovery
shell. It fills the eight demand-backed window slots, shows a magenta eighth
window, and deliberately attempts a ninth. Expect `Wayland window backing
rejected`, `BASICOS_BACKING_NINTH_REJECTED`, `BASICOS_BACKING_GUEST_OK` and exit
zero. Capture the actual eighth-window screen and verify equal allocation and
release totals. The test validates bounded failure, not an unlimited number of
windows and not a Chrome launch.
