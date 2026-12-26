# Bounded TCP close completion

The last file descriptor may close before the peer sends FIN. Keep a small
tuple-only closure record, reserve the local port and acknowledge the peer
without retaining the application or payload buffer. Use a loopback host
listener on TCP port 38165. When the guest sends X reply R; after the
guest's write side closes, wait 200 ms and half-close the host write side.

Compile and run `tcp-active-close.c` inside the actual BasicOS VM, capturing
only packet headers. Compare the sequence number of the host FIN and
the guest ACK; the guest deliberately performs no socket calls for eight
seconds after close. The prior kernel had no ACK during that interval.
The candidate acknowledged the peer FIN after 1.69 ms. Both guest
programs exited 0.

Run `tcp-active-close-reuse.c` with the same host and packet capture. It
checks local port reservation immediately after close and rebinding after
the 60-second closure expiry.

Repeat `tcp-background.c`, `tcp-keepalive.c` and
`tcp-http-keepalive.c` to check existing behavior. The closing table
is capped at 64 metadata records and does not retain application buffers.
32-bit recovery keeps the previous immediate-close behavior.
