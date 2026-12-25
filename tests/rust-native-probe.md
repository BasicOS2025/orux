# Real kernel installed native Rust diagnostic

`nativeelfprobe rust` runs the original no_std Rust application in
`rust-native-probe.rs` directly in x86-64 hardware user mode of the
actual BasicOS recovery kernel. The program performs 500,000 state/hash
iterations and checks the deterministic checksum f78fa915, then
uses the bounded console syscall and exits.

The diagnostic accepts only the exact installed ELF at
`/usr/bin/rust-native-probe`, of size 5112 bytes and SHA-256
a066086f08f9fb37612260c20b024e340980210c4c6eba79e85a88024962bff3.
It validates the high-address static ELF segments, rejects W+X and
bounds violations, maps separate NX stack and RX code, and runs under
the reversible watchdog. It reserves 64 KiB transiently; the tested
fixture needs only 8 KiB of committed user pages. Both data staging
and native page reservation are released. This is not arbitrary Rust
application support or a full Linux syscall ABI.

## Reproduce

The pinned fixture was compiled with verified rustc 1.101.0
(4fe83d837 2026-12-22) and x86_64-unknown-none std/core target:

    rustc --edition=2024 --target x86_64-unknown-none -Dwarnings \
      -C panic=abort -C opt-level=z -C relocation-model=static \
      -C code-model=large -C link-arg=-Ttests/rust-native-probe.ld \
      -C link-arg=--no-pie -C link-arg=--build-id=none \
      tests/rust-native-probe.rs -o rust-native-probe

Verify the exact SHA-256 before packaging. Place the file in
usr/bin/rust-native-probe in a disposable Debian-format test package
with Architecture: amd64. In an isolated BasicOS recovery guest,
install the package with dpkg, then run:

    nativeelfprobe rust
    nativeelfprobe rust
    nativeelfprobe rust
    nativeelfprobe parallel
    nativeprobe watchdog
    ramzip test

Expect `NATIVE_RUST_VERIFIED_INSTALLED_ELF`,
`BASICOS_NATIVE_RUST_CHECKSUM_OK`,
`NATIVE_REAL_KERNEL_RUST_ELF_OK` and `NATIVE_RUST_PROBE_OK`.
Repeat after reboot without reinstalling. A missing or same-size
modified ELF must be rejected without native page allocation, and the
watchdog and RAMZIP tests must still succeed.
