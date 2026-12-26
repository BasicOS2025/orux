# Nonblocking protocol pumps with concurrent TCP connections

Direct Chrome repeatedly timed out after successful TCP connects.
A real single-threaded epoll/SSL client with multiple outstanding
connections reproduced the failure: the old epoll returned every
writable connection in a single batch, so the protocol pump generated
all ClientHellos before processing any server responses. The serial
crypto workload exceeded a peer's ten-second handshake deadline.

Deliver at most one eligible TCP stream event per epoll_wait call,
favor actual readable streams over starting more write-ready work,
and rotate through descriptors. A writable/error event gets a turn
after at most four read selections when both classes are eligible.
Ordinary eventfd/pipe/UDP registrations are not subject to the TCP
batch limit; the cursor also rotates when they are delivered. An
eligible but undelivered edge or one-shot remains armed. This is
legal epoll batching (up to maxevents), not changed clock semantics,
certificate policy, a TLS proxy, or protocol-specific packet parsing.
No new connections or bytes are fabricated.

## Verified concurrent hybrid TLS

Build tls-multi-guest.c with gcc -O2 -lssl -lcrypto; install the ELF
as /apps/tls-multi.elf into an isolated test filesystem with actual
glibc, loader and OpenSSL 3.5 dependencies. Generate a short-duration
fixture certificate SAN DNS:basicos.test and place the public CA only
at /etc/ssl/basicos-fixture-ca.pem in this disposable fixture. The
host listens on 127.0.0.1:38186 and responds to PING with PONG after
a real TLS 1.3 handshake. Start the 10-second peer deadline at actual
ClientHello (not TCP accept). The guest requires X25519MLKEM768,
SSL_VERIFY_PEER, hostname verification, real nonblocking connect,
SO_ERROR, getpeername, and EPOLLET/EPOLLONESHOT rearming. Run with
argument 1, 4, 8 or 16. Verify every certificate and exchange, guest
exit 0 and host PONG counts. Never install the test CA in production.

Actual QEMU TCG 1 GiB, one CPU, verified results:

| Concurrent connections | V185 completed | V186 completed |
|---:|---:|---:|
| 1 | 1/1 | 1/1 |
| 4 | 2/4 | 4/4 |
| 8 | 1/8 | 8/8 |

V185 timed out the remaining connections at the host's genuine
handshake deadline. V186 also passed 8/8 and 16/16 with a simulated
100 ms server delay before handshake work, longest handshake 4.98
and 5.56 seconds respectively, with no deadline extension. These
are controlled nonblocking client tests, not a claim of verified
Chrome rendering of Google.com.

## Read/write fairness and ordinary epoll regression

Build tcp-epoll-fair-guest.c and run against a loopback server on
38187. Client R receives X and intentionally leaves it unread;
client W waits for writable readiness. An ordinary eventfd is also
ready. The host expects A and B from the respective connections.
The writer must receive an event no later than the fifth epoll call
while the reader remains ready; eventfd must also be delivered.
Actual candidate writer_at=5, four reader events, five eventfd
events, correct host A/B, exit 0.

Actual existing epoll-pool-guest.c (fork, dup, reuse and cleanup),
net-idle-poll.c (idle reads and 30 ms deadline), RAMZIP and both
freestanding kernels + make verify-native all passed.
