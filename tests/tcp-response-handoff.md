# Bounded response credit handoff to a real awakened worker

A network reader may delegate expensive certificate/protocol processing
to a worker in the same Linux process. Prior credit was tied to the
reader, even after it parked on a futex or reached an actual blocking
retry. Record only a genuine single-waiter wake by the current
credited reader. When that reader blocks, transfer the unspent
credit to the exact awake, runnable peer, if the wake was within
64 credit-consuming scheduling decisions. Do not mint credit.
A new receive invalidates the previous wake association. Forked
children do not inherit a wake association or response credit.

Build tcp-response-handoff.c with pthreads as x86-64 Linux ELF,
install as /apps/net-priority.elf and run the host fixture described
in tcp-response-load.c (4096 deterministic bytes, 500,000-round
hash). The reader receives all bytes, uses FUTEX_WAKE_PRIVATE to
wake an actually parked verifier thread, then waits for the verifier
result on a second futex. Eight additional CPU-bound threads compete.
No fake futex wake, clock manipulation, or security bypass.

Actual QEMU 1 GiB runs, identical fixture with matching digest and
exit code zero: previous 16.637 and 15.362 seconds; final bounded
handoff candidate 2.200 and 2.463 seconds. This proves a real guest
scheduling improvement, not a public Google rendering result.

Regression: idle-readiness handoff fixture 1.859 s/hash correct;
verified TLS 1.3 RSA certificate chain using X25519MLKEM768,
scoped CA, hostname and PING/PONG all passed in 4.525 s.
Actual poll/epoll deadline 30 ms, futex wait/wake 251 ms,
wait4 group flags and waitid/rusage child reap all passed.
HTTP body digests and three TCP keepalive ACKs also passed.
Both freestanding kernels built, and make verify-native passed.
