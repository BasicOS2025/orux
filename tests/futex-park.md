# Park private futex waits until a real wake

Linux's futex wait/wake implementation
(https://github.com/torvalds/linux/blob/master/kernel/futex/waitwake.c)
does not return a value-mismatch error merely because no thread is runnable.
BasicOS's cooperative thread loop previously made an indefinitely waiting
thread runnable with EAGAIN when every thread was parked, even if a peer
had a pending timer. That forced applications to retry early.

A real pthread guest reproduces the issue: the main thread waits on a
private futex, while a second thread sleeps 250 ms before changing the word
and waking it. Prior kernel: result -1, errno 11, elapsed 1 ms, worker woke
zero waiters, exit 4. The corrected kernel leaves the waiter parked and
continues scheduling peers and timers. Three fresh VM runs returned success
at 251/248/249 ms, exactly one waiter was woken, exit 0.

Both kernel builds and verify-native passed, as did real UNIX socket
timeouts, Debian wc/od, native isolated parallel processes, Rust,
the native huge-page fixture, watchdog and RAMZIP. The separate speculative
clock-scheduling shortcut was not retained. This does not implement every
Linux process-shared futex operation or prove a complete desktop speedup.
