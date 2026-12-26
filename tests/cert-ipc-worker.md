# File reads across discontiguous guest backing and certificate workers

The real Chrome NetLog traced TCP connect and inbound TLS flight in
tens of milliseconds, followed by a certificate verifier request that
was cancelled after approximately 29 seconds. A separate-process
certificate worker fixture reproduced a lower-level error in V186:
`read(2)` of a real fixture CA file returned EFAULT at an address
whose requested range crossed two independently backed 4 KiB pages.
The kernel had required one contiguous host backing region for the
whole user buffer.

For ordinary disk files, retain the existing direct bulk path. If the
valid virtual range spans backing regions, preflight each writable
page, then read into each actual backing region, accounting for actual
bytes and positional/non-positional offset semantics. A read-only or
unmapped page is not writable; the preflight rejects invalid ranges
before modifying bytes or the file offset. The existing memfd handling
is not replaced by exFAT reads.

The real TLS fixture then validated the X509 chain under no load, but
certificate work under eight competing interpreted worker threads
could still exceed the peer's actual 30 s handshake deadline. Expand
the finite causal response allowance for a real large TCP receive to
4096 scheduling decisions and the debitable IPC/eventfd donation cap
to 4032. Existing ownership/scope/expiry checks remain, process-round
credits remain capped, actual foreground Wayland input preempts it,
and every 64 decisions allows ordinary round-robin scheduling. This
does not adjust the clock, TCP/TLS timeouts, certificate policy, or
sandbox protections.

## Reproducible isolated guest tests

* Build `file-read-span-guest.c` as /apps/file-span.elf with gcc -O2.
  Install an actual PEM file of 1024–4096 bytes at
  /etc/ssl/basicos-fixture-ca.pem. It checks a read across independently
  committed pages, exact bytes, pread offset neutrality, and a second
  page made read-only whose preflight must fail with EFAULT without
  altering first-page contents or the descriptor offset.
* Build `cert-ipc-worker-guest.c` as /apps/cert-ipc.elf with
  gcc -O2 -pthread -lssl -lcrypto. Stage real libc, loader, OpenSSL
  3.5 and dependencies. Generate a temporary RSA3072 root and
  intermediate and RSA2048 leaf with DNS SAN basicos.test and TLS
  server EKU. Install only the test root in the disposable guest.
  Host listens at loopback port 38191, virtual guest 10.0.2.2, TLS 1.3
  with X25519MLKEM768, presenting leaf+intermediate. It starts a 30 s
  timeout at actual ClientHello, requires TLS and PING/PONG. Guest TLS
  test callback sends real DER via AF_UNIX to a separate verifier
  process, then a pthread/futex worker uses actual X509_STORE_load_file,
  X509_verify_cert, server purpose and hostname validation; the callback
  returns success only on the actual result. Run with argument 0 or 8.
  Compile with -DBASICOS_WRONG_HOST as /apps/cert-ipc-bad.elf to verify
  mismatched hostname rejection. Never install the fixture CA on
  production or use the fixture callback in Chrome.

## Actual V186 vs V187 VM checks

V186 cross-page read: -1, EFAULT (14); V187 read 1509/1509 bytes and
pread/protection regression exit 0.
V186 cross-process no-load certificate verification failed when loading
its CA file. File-span fix alone: no-load verify success, IPC 7.910 s,
real TLS/PING/PONG exit 0. With eight busy threads the worker verified
the real chain but IPC took 54.969 s, and the host timed out.
With the bounded response-credit candidate, eight-thread IPC 8.235 s,
actual host TLS 21.161 s, PING/PONG and guest exit 0. These are controlled
guest results, not proof that Google renders in the real Chrome UI.

Repetition with eight busy threads: IPC 8.505 s, host TLS 23.629 s,
verified PING/PONG, exit 0. The mismatched hostname fixture returned
X509 error 62, peer received a bad-certificate alert, and the fixture
confirmed rejection. The exact file-span regression passed again.
Eventfd ordinary, coalesced and cross-process reader regressions
returned the exact host hash with exit 0 (2.685, 20.230 and 23.065 s).
Real Wayland input under network load changed 476128 red framebuffer
pixels to 476128 green pixels in 0.461 s, with host reply D and exit 0.
Both freestanding kernels and `make verify-native` passed.

One 16-connection mixed RSA hybrid-TLS run initially had 15/16
PING/PONG despite 16/16 certificate verifications. Sequential retest
with the same guest disk and 100 ms fixture delay: V186 15/16,
V187 16/16 (maximum peer handshake 9.256 s with the same 10 s
deadline); V187 guest exit 0. This is not evidence that every
16-connection burst will always meet the deadline.
