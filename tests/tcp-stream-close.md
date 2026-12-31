# Established TCP stream termination and socket error consumption

An ordinary established stream can finish normally or be closed with an
error by its peer. The pending terminal error must be reported once, while
the closed state and hangup remain visible. A normal peer FIN still permits
the existing half-closed behavior. Buffered data is delivered before a
pending receive error. No access-control or TLS validation policy changes.

The local fixture uses a TCP server bound to 127.0.0.1:38199, with five
small requests, each echoed after XOR with 0x55. Request 1 is followed by
a normal write shutdown, requests 2 and 4 by an ordinary abortive server
close, request 5 by three buffered bytes followed by abortive close, and
request 3 is a fresh successful connection after the tests.
Run the server on the host and the guest fixture in a disposable VM.
Compile with:
```sh
gcc -O2 -Wall -Wextra -Werror tests/tcp-stream-close-guest.c -o stream-close.elf
python3 tests/tcp-stream-close-fixture.py
```
The native Linux control accepts argument 127.0.0.1. The BasicOS guest
defaults to QEMU NAT host 10.0.2.2. Stage the ELF and matching glibc/loader
in a fresh test disk and run `run /apps/stream-close.elf`.

| Observation after established peer abort | Linux | V193 | V194 |
|---|---:|---:|---:|
| poll/epoll before consuming error | 0x1d | 0x09 | 0x1d |
| poll/epoll after consuming error | 0x15 | 0x09 | 0x15 |
| getpeername result | ENOTCONN | success | ENOTCONN |
| consecutive SO_ERROR | 104, 0 | 104, 104 | 104, 0 |
| recv after error consumption | EOF | 104 | EOF |
| send after consumption (MSG_NOSIGNAL) | EPIPE | 104 | EPIPE |

Actual isolated Linux/V193/V194 runs confirmed exact host requests 1–5
and preserved buffered ABC bytes. Native and V194 exited 0; V193 exited
6. Normal FIN masks and fresh connections were unchanged. V194 also
passed 24 concurrent nonblocking connections, refusal readiness,
17/17 IPC operations including denied protected-page access,
socket queue, epoll pool, Unix timeout, both kernels and verify-native.
Actual TLS 1.3 PING/PONG with verified hostname passed; wrong hostname
was rejected with X509 error 62 and a peer certificate alert.

This does not establish the exact cause of the browser's YouTube failure.
Full Chrome, Google and YouTube playback still need an actual GUI test.
