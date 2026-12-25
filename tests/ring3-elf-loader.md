# Standalone native Rust ELF fixture

This is a deliberately constrained **test-only** static ELF loader. It
uses the two-address-space ring3 proof's page tables and syscall entry
instead of the production BasicOS ELF interpreter. A real Rust
`no_std` x86-64 ELF executable is loaded from a Multiboot module and
run twice at identical virtual addresses with private writable pages.
Only one RX PT_LOAD and one RW/NX PT_LOAD at the fixed fixture addresses
are accepted. Headers, file ranges, memory ranges, entry and permissions
are validated before copying, and the source module remains
supervisor-only. The proof accepts no dynamic linker or arbitrary
application ABI.

Build the Rust fixture with a verified Rust toolchain and
`x86_64-unknown-none` target:

    rustc --edition=2021 --target x86_64-unknown-none -C panic=abort -C opt-level=z -C relocation-model=static -C link-arg=-Ttests/ring3-elf-rust.ld -C link-arg=--no-pie tests/ring3-elf-rust.rs -o build/ring3-elf-rust.elf

Build as for [ring3-proof.md](ring3-proof.md), substituting
`tests/ring3-elf-loader.c` for `tests/ring3-proof.c`. Keep
`tests/ring3-proof-asm.S` for the test syscall and privilege transition.
Copy the generated Rust ELF into the ISO boot directory and add
`module2 /boot/ring3-elf-rust.elf ring3-elf-rust.elf` immediately
after the Multiboot kernel command. Use the same QEMU test settings.

Expect NATIVE_RUST_ELF_LOAD_OK, two NATIVE_RUST_ELF_RING3_OK lines,
two private-VA confirmations, NATIVE_RUST_ELF_TWO_CONTEXTS_OK, and
QEMU exit status 33. The Rust fixture also checks that syscall buffers
pointing into supervisor memory or crossing the data page are rejected.

For isolated negative tests, modify only a copy of this generated test
ELF's first program header flags from RX (5) to RWX (7), or its file
size to a value beyond the module. The loader must report
NATIVE_RING3_FAIL ELF permissions or ELF segment bounds respectively,
no user success marker, and QEMU exit status 35. Do not use these test
kernels to run untrusted binaries. They are not production Linux/Rust,
Chrome, dynamic loader, scheduler, or driver support.
