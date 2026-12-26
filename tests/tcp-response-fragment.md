# Preserve post-read CPU credit across small TCP fragments

A multithreaded TCP protocol reader can consume a large record, then
immediately read a tiny header or trailing fragment. In the previous
credit policy, the small read replaced the same thread's remaining
1024-quantum credit with 64. Preserve the unspent credit of the same
reader, while another reader may still establish its own credit.
Blocking, exit, ordinary peer scheduling, and the credit bounds remain
unchanged.

## Deterministic regression

Compile tcp-response-fragment.c as an x86-64 Linux ELF with pthreads,
installed as /apps/net-priority.elf in a test guest. The host listens
on port 38171 and, after receiving X, sends 4097 bytes of
(i*17+9)&255 in a single stream. The guest deliberately consumes the
final byte in a separate syscall, then hashes 500,000 LCG rounds.
Check the complete reply hash and guest exit 0 as in tcp-response-load.c.

Actual QEMU 1 GiB guests with 12 competing threads: prior credit policy
25.206 seconds, corrected policy 2.029 and 2.103 seconds, all with
matching hash and exit 0. This measures a real guest's record-to-reply
latency, not a claim about external web page loading.

## TLS chain regression

Compile tls-response-chain.c with pthreads, OpenSSL 3.5 libssl/libcrypto.
It enforces TLS 1.3, X25519MLKEM768, SSL_VERIFY_PEER and hostname
verification. Generate a short-lived fixture-specific RSA root
(3072-bit), two CA intermediates (3072-bit and 2048-bit), and 2048-bit
server leaf for basicos.test. Mark CA certificates basicConstraints
CA:TRUE with suitable path-length limits, keyCertSign/cRLSign; leaf
CA:FALSE, digitalSignature, serverAuth and DNS:basicos.test SAN.
Install only the fixture root at /etc/ssl/basicos-fixture-ca.pem in
the isolated test disk. Never add that fixture CA to production trust.
The local server presents leaf plus both intermediates, listens on
port 38172, starts a ten-second handshake deadline at the ClientHello,
receives PING, sends PONG. Confirm group X25519MLKEM768, X509_V_OK,
both payloads and guest exit 0.

Actual repeated 1 GiB VM results with eight competing threads:
prior 4.859 and 3.736 seconds; corrected 3.440 and 4.100 seconds.
All completed the verified TLS 1.3 exchange and exited zero. Timing
samples overlap; this is a compatibility and regression check, not
a demonstrated improvement to real Google or Chromium rendering.
Both complete freestanding kernels built; make verify-native passed.
The real persistent HTTP test verified both 65,536- and 77,186-byte body digests, and three real keepalive probes received ACKs; both guest tests exited zero.
