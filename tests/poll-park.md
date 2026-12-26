# Blocking poll retries in scheduled Linux children
A blocking select/poll/epoll operation with no ready descriptor was
previously retried as a runnable thread. A Chrome-sized process can
have many such threads, consuming CPU and retaining a network scheduling
boost while actually idle. Scheduled child tasks now park an unsuccessful
readiness check for up to 2 ms (or until the original deadline, if
earlier). The original syscall registers and instruction pointer remain
intact; the retry is not a completed sleep or futex. Transport service
continues independently. A process without runnable threads cannot spend
the network boost on repeated idle scans. No clock changes, synthetic
readiness or TLS validation changes are involved.

## Real guest virtual-machine fixture
Build poll-park-load-guest.c as a Linux x86-64 ELF with gcc -O2 -pthread,
place as /apps/poll-park-load.elf with its actual glibc and loader in the
test filesystem, and run it via the BasicOS shell. It forks/execs a
scheduled child, checks finite empty 40 ms poll/select/epoll waits and
zero-time ready checks, then starts 18 threads blocked on poll, select
and epoll (with real eventfds). The worker computes a known integer
hash, wakes every thread and joins it. Actual QEMU TCG 1 GiB results:

| Exact V183 baseline milliseconds | V184 candidate milliseconds |
|---:|---:|
| 6506 | 3886 |
| 6810 | 3433 |
| 6686 | 3908 |

All six runs returned hash 97726a1b33211fb0, verified descriptor wakeups,
exit 0 and RAMZIP_OK. Median compute time 6686 -> 3886 ms (41.9% shorter).
This is a controlled workload with blocked threads, not a Chrome startup
or physical PC performance claim.

## Real verified TLS regression
The existing tls-response-load.c test with eight busy threads completed
an actual TLS 1.3 handshake in 2.77s on the candidate, with certificate
and hostname verification, PING/PONG, and exit 0. The new
tls-poll-load-guest.c variant also starts eight epoll-blocked eventfd
waiters and wakes and joins them after the TLS exchange; actual candidate
handshake 3.40s, verified certificate, PING/PONG, exit 0. Use the isolated
certificate and host server described in tls-response-load.md; the test
CA must not be installed into production. The standalone and concurrent
runs are not a paired TLS latency benchmark. No claims of correct Google
page rendering are made from these fixtures. Both freestanding kernels
and make verify-native passed.
