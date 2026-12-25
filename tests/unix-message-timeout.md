# Native UNIX socket timeout regression

The independent BasicOS kernel's x86-64 Linux syscall path supports real
`SO_RCVTIMEO` and `SO_SNDTIMEO` timeval options for local UNIX sockets, using
both the old and new Linux option numbers. Values belong to the underlying
socket, not a particular descriptor, and accepted sockets inherit the listener
values. Invalid timevals and short option buffers are rejected.

Blocking `read`, `write`, `readv`, `writev`, `send`, `recv`, `sendmsg`, `recvmsg`
and local `accept`/`accept4` replay the original syscall while allowing actual
runnable peers to progress. A real monotonic deadline is saved per CPU/thread
context. Expiry returns EAGAIN without consuming queued data; O_NONBLOCK and
MSG_DONTWAIT still return immediately. No fabricated EOF, connection, byte or
clock is introduced. This is a bounded Linux-style UNIX IPC implementation,
not the complete Linux kernel socket API; the timeval ABI is x86-64 only.

## Actual guest test

```
gcc -O2 -static -pthread -Wall -Wextra -Werror tests/unix-message-timeout.c -o unix-message-timeout
```

Place the test on a disposable BasicOS guest disk at
`/usr/bin/unix-message-timeout`. Run `run /usr/bin/unix-message-timeout` in
its native recovery shell. The probe checks 180 ms receive/send/accept
timeouts, nonblocking flags, descriptor sharing, delayed real peer threads,
accepted socket inheritance, and SOCK_SEQPACKET. Require
`BASICOS_UNIX_MESSAGE_TIMEOUT_OK` and exit zero. The previous implementation
returned ENOPROTOOPT on the first timeout setter.

Run the original Rust Linux I/O probe and the nonblocking two-body TCP
keepalive probe against their actual loopback HTTP fixture, plus native
parallel, native ABI and RAMZIP tests. These are separate compatibility
regressions, not evidence that Chrome's visual startup has completed.
