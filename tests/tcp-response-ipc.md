# Conserve bounded network response credit across real local IPC

A browser's TLS/network process can delegate work to a different
process. A normal local socket queue previously carried bytes but
not the remaining CPU response allowance. On a real enqueue into an
empty ordinary local socket, debit the credited sender, retaining
64 thread credits and half of its process-round credit. Attach at
most 960 thread credits and 128 rounds to the first unread segment.
Only actual consumption transfers the one-shot hint, within the same
guest user namespace, effective UID, and session. Mixed senders,
a closed queue, a mismatched recipient, or expiration after five
seconds discard it. Do not mint extra credit or boost pipes/devices,
Wayland, netlink, or network sockets. No security or trust changes.

Build tcp-response-ipc.c with pthreads as Linux x86-64 ELF, install
as /apps/net-priority.elf. Run the 4096-byte host TCP fixture described
in tcp-response-load.c. Network worker sends one byte to a real
forked verifier process through AF_UNIX, waits for the verified hash,
and returns it to the host. Eight threads compete in the verifier.
For the expiry check compile with -DBASICOS_IPC_EXPIRY, so the
recipient sleeps seven seconds before actual consumption.

Actual 2 GiB QEMU guest results; every returned hash matched and
guest exited zero:
- Prior: 21.015 and 19.242 seconds.
- Final bounded IPC candidate: 2.240 and 2.234 seconds.
- Expired hint variant: 26.690 seconds, consistent with ordinary
  unboosted processing after the deliberate wait.

Actual socket queue reuse, SCM_RIGHTS, Unix message timeouts and
epoll pool/fork/dup reuse all passed. Real TLS 1.3 X25519MLKEM768
certificate-chain verification and PING/PONG passed in 3.846 s;
futex handoff regression 2.422 s; HTTP body digests, three TCP
keepalive replies, both freestanding kernels and verify-native passed.
This is isolated protocol/IPC evidence, not public Google rendering.
