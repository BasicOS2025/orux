# Stream connection refusal readiness and SO_ERROR

A failed nonblocking connect is a completed operation, not an indefinitely
pending socket. Linux reports readable/writable readiness, the pending error
and hangup in poll/epoll. Reading SO_ERROR consumes the pending error, but
hangup remains visible, even when not requested by the application. BasicOS
had omitted the read and hangup states and kept returning the error bit
after SO_ERROR was cleared.

The change corrects only the completed failed-connect readiness state and
the network poll/epoll event mask. Successful TCP and UDP behavior and
certificate/security policy are unchanged.

## Functional checks in isolated guests

Compile the three guest fixtures with a Linux x86-64 compiler:
```sh
gcc -O2 -Wall -Wextra -Werror tests/tcp-connect-lifecycle-guest.c -o tcp-connect-lifecycle.elf
gcc -O2 -Wall -Wextra -Werror tests/tcp-connect-refusal-guest.c -o tcp-connect-refusal.elf
gcc -O2 -Wall -Wextra -Werror tests/tls-connect-lifecycle-guest.c -lssl -lcrypto -o tls-lifecycle.elf
gcc -O2 -Wall -Wextra -Werror -DWRONG_HOST tests/tls-connect-lifecycle-guest.c -lssl -lcrypto -o tls-lifecycle-bad.elf
```

Use only a local controlled listener: bind TCP 38199 to 127.0.0.1,
reply to each received byte by XORing it with 0x55, and leave TCP 38198
unbound for an ordinary refused connection. QEMU guests use the default
10.0.2.2 address; running the basic two fixtures natively with argument
127.0.0.1 provides an independent Linux control. Run each in a fresh VM
with the actual guest loader and libc. The successful fixture performs
three rounds of eight nonblocking connections, checks epoll readiness,
SO_ERROR, local and peer addresses, payload, dup/close, and reopening.
The refusal fixture checks the failed connection's error and peer state,
poll and epoll before/after SO_ERROR, unrequested hangup, select readiness,
then verifies an ordinary successful new connection.

For the TLS fixture, replace the local echo listener with a TLS 1.3
server presenting an ephemeral test certificate with SAN DNS:basicos.test
and responding to PING with PONG. Stage the real OpenSSL libraries and
the public fixture certificate at /etc/ssl/basicos-fixture-root.pem in
the disposable guest only. The guest verifies the certificate and
hostname; the wrong-host build must reject the same certificate.

## Observed paired results

| Readiness | Linux control | V192 | V193 candidate |
|---|---:|---:|---:|
| epoll connect refusal | 0x1d | 0x0c | 0x1d |
| poll after SO_ERROR | 0x15 | 0x0c | 0x15 |
| epoll after SO_ERROR | 0x15 | 0x0c | 0x15 |
| poll unrequested hangup | 0x14 | 0x0c | 0x14 |
| epoll unrequested hangup | 0x14 | 0x0c | 0x14 |

The Linux control and V193 actual QEMU guest passed the fixture; V192
failed the readiness comparison with exit 3. V192 and V193 both completed
all 24 concurrent lifecycle connections with the exact 24-byte host
results and guest exit 0. The V193 kernel builds, verify-native, IPC span
17/17, socket queue, epoll pool and Unix message timeout regressions passed. Actual TLS 1.3
valid hostname/certificate completed PING/PONG and exited 0; the wrong
hostname produced X509 verification error 62 and a peer bad-certificate
alert, and the expected rejection fixture exited 0.

This is a concrete Linux ABI compatibility correction, not proof of the
root cause of Chrome's YouTube error and not proof of actual playback.
