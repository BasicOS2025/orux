# TCP record-to-response and verified TLS under thread load

A real local Google capture showed DNS and TCP success, the complete
server TLS flight ACKed, but the client continuation arrived after the
peer's 10-second close. Keep transport correctness and certificate
verification separate from CPU scheduling. The scheduler grants a
bounded post-read credit only on real consumed TCP data. Other peers
retain their regular turns, and a waiting thread always yields.

## Deterministic TCP test

Build tcp-response-load.c as Linux x86-64 ELF with pthreads. On the host,
listen on loopback TCP 38171; upon receiving X, send 4096 bytes of
(i*17+9)&255 and record time until the guest returns its eight-byte LCG
hash. Verify the hash matches 500,000 iterations starting at
0x123456789abcdef0, multiplier 6364136223846793005, modulo 2^64.
The previous kernel measured 23.596 s; the 512-credit intermediate
candidate measured 9.583 s; the final 1024-credit candidate 2.180 s.
All guest/data/hash checks passed in actual QEMU 1 GiB tests.

## Verified TLS test

Build tls-response-load.c as Linux x86-64 ELF with pthreads and real
OpenSSL 3 libssl/libcrypto, with their actual shared dependencies.
Generate a short-lived self-signed EC P-256 certificate **only for this
isolated fixture**, SAN DNS:basicos.test; put its public certificate at
/etc/ssl/basicos-fixture-ca.pem in the test guest. Do not install it into
the production trust store. On the host, listen on loopback 38172 with
TLS 1.3 and this certificate. Wait for ClientHello bytes before applying
a 10-second handshake deadline, then receive PING and send PONG.
The client uses SSL_VERIFY_PEER, SSL_set1_host, an explicitly scoped
fixture CA, and checks X509_V_OK. It never bypasses verification.

Actual VM previous kernel: server handshake deadline 10.002 s,
timeout, no completed bidirectional exchange. Final candidate
two trials: verified TLS 1.3 handshake 6.798 s and 7.059 s, PING/PONG
succeeded, guest exit 0. Existing real keepalive probes and persistent
HTTP body hash regressions also passed. This is evidence for the
processing-time fix, not yet proof of public Google page rendering.
