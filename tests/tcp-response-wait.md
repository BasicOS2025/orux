# Do not spend response credit on blocked retries

The interpreter represents some blocking Linux syscalls by retrying the
original instruction after yielding, rather than a futex/deadline waiter.
A TLS or Wayland reader can have unspent priority, then wait for a peer.
The ordinary scheduler mistakenly retained the same thread and consumed
its response credit on unsuccessful readiness scans. Rotate without
consuming credit at explicit blocking retry points: poll/select/epoll,
blocking I/O, waitid/wait4, and blocking file locks. This retains the
real syscall and deadline, and does not increase the original credit
or change the normal instruction/syscall scheduling path.

Compile tcp-response-wait.c with pthreads as x86-64 Linux ELF and
install as /apps/net-priority.elf. Run the host TCP fixture from
tcp-response-load.c instructions (4096 bytes, 500,000-round hash).
The guest reads the complete record, signals a peer thread to write
an edge-triggered epoll pipe, waits on that pipe and only then
computes and returns the hash; eight additional threads compete.
The real 1 GiB QEMU guest measurements:

| Kernel | epoll wait | server record-to-reply |
|---|---:|---:|
| Prior | 51 ms | 18.170 s |
| Corrected | 28 ms | 1.638 s |
| Corrected | 15 ms | 1.602 s |
| Prior | 48 ms | 19.416 s |

All four returned the expected hash and exit 0. The wait itself was
short even previously; the large delay was the loss of useful credit
before subsequent processing. This is not a claim that public Google
has been rendered yet.

Regression in actual guests: 4096+1-byte record 2.110 s/hash correct;
TLS 1.3 X25519MLKEM768 with verified fixture RSA chain 3.038 s and
PING/PONG; both HTTP body digests and all three TCP keepalive ACKs
passed. Idle poll/epoll regressions reported an actual 30 ms wait;
futex park/wake observed 250 ms; wait4 group flags and waitid/rusage
child-reap probes all exited zero. Both kernels linked, and
make verify-native passed.
