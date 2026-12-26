# Foreground input-to-paint under thread load

Build `ui-response-guest.c` as a Linux x86-64 ELF with pthreads. This is
an isolated Wayland fixture, not the production desktop. It forks a
client with a genuine Wayland top-level, attaches a red SHM buffer and
creates 20 busy worker threads. After READY, click the red surface and
send an actual A key through the VM's virtual keyboard. On KEY_RECEIVED
it commits a green buffer; GREEN_FRAME means the server roundtrip has
completed. Verify the actual framebuffer changes red to green, along
with fixture exit status 0. Record host monotonic time from keyboard
event to the guest markers. Do not substitute serial input for the key.

Four alternating actual QEMU 1 GiB trials, same fixture and active VM
conditions: baseline key-to-green 0.893, 0.789, 0.755, 0.935 seconds
(median 0.841); candidate 0.184, 0.300, 0.345, 0.338 seconds
(median 0.319). Every trial showed real red then green framebuffer
pixels and exit 0. A bounded foreground process credit and a short
post-read thread credit are refreshed only by genuine Wayland input
and by successful consumption by its owner. Other peers retain their
normal turns; a blocked thread is never kept on CPU. This fixture
does not establish Chrome's complete page-rendering latency.
