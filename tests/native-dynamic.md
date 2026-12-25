# Standalone native Debian dynamic ELF experiment

This is a **test-only** native ring-3 Linux-style ABI fixture, separate
from production BasicOS. It loads a trusted real Debian coreutils
`/usr/bin/echo` PIE and its actual `ld-linux-x86-64.so.2`, builds a
Linux initial stack/auxv, and lets the interpreter resolve the signed
`libc.so.6` through an explicitly read-only three-module fixture
filesystem. Native machine instructions run in hardware user mode;
page tables and pointer checks protect supervisor memory. It executes
the fixed command `echo BASICOS_NATIVE_DYNAMIC_OK` and exits.

The test supports only a bounded subset of ELF/mmap/file-descriptor,
clock-independent startup, random, TLS and console operations; it is
not an arbitrary ELF loader or a production Linux ABI. No host
filesystem is visible. No app can register a new module. User write
opens are denied; unknown paths return ENOENT; W+X and dynamic
interpreter path changes are rejected. Mapped private pages are copied
into guest-owned supervisor-backed memory; physical reclamation,
file sharing, signals, process scheduler, seccomp, namespaces,
network and graphics are intentionally not implemented here.

Verified amd64 Debian trixie fixture package files, extracted from
trusted signed APT packages:

* coreutils `/usr/bin/echo` SHA256
  416903b966ea8a2fc3b11e09b03a30e09aaf3b2e8f5a581b4c1b80899edf545f
* libc6 `/lib64/ld-linux-x86-64.so.2` SHA256
  8642358c60bdf4579911381070c69cc7b1a447809b73d483ce799c4421609d21
* libc6 `/lib/x86_64-linux-gnu/libc.so.6` SHA256
  cc7377e8816cefadbb4ee083f5387f67a4a883d90bc273160842a6ac075af662

## Reproduce

Use the build instructions in [native-busybox.md](native-busybox.md)
for the test entry assembly and test linker script, substituting
`tests/native-dynamic.c` for the fixture C source. Copy the three
known signed package ELF files into the ISO as
`/boot/echo`, `/boot/ld-linux` and `/boot/libc`.
Use three GRUB module commands in this exact order after multiboot2:

    module2 /boot/echo echo
    module2 /boot/ld-linux ld-linux
    module2 /boot/libc libc

Use the same QEMU settings. Expect NATIVE_DYNAMIC_ELF_LOAD_OK,
NATIVE_DYNAMIC_RING3_ENTER, BASICOS_NATIVE_DYNAMIC_OK (actual
coreutils echo stdout), NATIVE_DYNAMIC_RING3_OK, and exit status
33. This proves a real dynamic linker and libc can execute this
specific program natively, **not** that Chrome or Electron works.

In a throwaway negative-test ISO, change only a copy of the
trusted echo fixture's executable PT_LOAD flags to RWX or change
a character in PT_INTERP. Expect pre-execution
NATIVE_DYNAMIC_FAIL ELF permissions/bounds or interpreter path,
no actual echo success marker, and exit status 35.
