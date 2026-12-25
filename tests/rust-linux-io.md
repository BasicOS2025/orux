# Installed Rust Linux ABI I/O probe

This is an original no_std Rust application compiled to a real static
x86-64 ELF and packaged as a Debian-format test package. It exercises
the Linux-style syscall interpreter, **not** Rust's full standard
library, arbitrary Rust applications, or hardware native execution.

The app creates its own temporary file exclusively, writes 4096
deterministic bytes, seeks and reads them, checks fstat length and
unlinks only its own file. It checks the monotonic clock and random
bytes, downloads and validates every byte of the 65536-byte local
HTTP fixture, and exercises unconnected TCP, blocking receive timeout,
getsockopt round-trip, MSG_DONTWAIT and O_NONBLOCK.

The test exposed ordinary blocking network reads returning EAGAIN
before data arrived. The kernel now cooperatively retries supported
blocking transfer syscalls, with the receive/send timeout state in the
endpoint and deadline owned by the saved thread context. Nonblocking
and MSG_DONTWAIT retain EAGAIN; the error queue is not treated as
normal payload. Timeval receive/send timeout options are supported on
x86-64; this is not yet the complete Linux socket timeout/flag ABI.

## Reproduce

With a verified Rust toolchain including the x86_64-unknown-none target:

    rustc --edition=2024 --target x86_64-unknown-none -Dwarnings \
      -C panic=abort -C opt-level=z -C relocation-model=static \
      -C link-arg=-Ttests/rust-linux-io.ld -C link-arg=--no-pie \
      tests/rust-linux-io.rs -o rust-linux-io

Place the ELF at usr/bin/rust-linux-io in a new Debian test package
with Architecture: amd64 and a basic DEBIAN/control file. Install it
on a disposable BasicOS guest with dpkg, not on the host. Run
tests/tcp-http-fixture.py on the host loopback and give the guest QEMU
user networking. In the guest, run /usr/bin/rust-linux-io and expect:

    RUST_LINUX_FILE_IO_OK
    RUST_LINUX_TIME_RANDOM_OK
    RUST_LINUX_HTTP_65536_OK
    RUST_LINUX_BLOCKING_TIMEOUT_NONBLOCK_OK
    RUST_LINUX_IO_ALL_OK

The process must exit 0. Reboot the same test disk and repeat without
reinstalling. Also run the existing nonblocking tcp-http-keepalive
probe; it must still verify both real response bodies and exit 0.
The native fixed/pair, native ABI and RAMZIP regressions are independent.
