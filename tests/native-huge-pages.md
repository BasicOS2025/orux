# Native x86-64 2 MiB / 4 KiB mappings

The supervisor identity mapping already uses 2 MiB pages (boot.S). The
isolated, digest-pinned native ELF runtime now supports 2 MiB user mappings
as well. The policy is conservative: a mapping must contain an entire 2 MiB
span, have aligned virtual and available physical addresses, be compatible
with W^X, and, for file-backed mappings, be wholly inside the actual file.
Small files and incomplete/alignment tails remain 4 KiB. No forced alignment
padding is allocated in the ordinary mapping path. Full-region protection
changes preserve the huge leaf; partial changes split it into 512 equivalent
4 KiB entries before changing the requested pages. A full huge unmap clears
the corresponding PDE. This follows the promotion/demotion principle
documented at https://docs.kernel.org/admin-guide/mm/transhuge.html rather
than replacing BasicOS with a Linux kernel.

`nativeelfprobe huge` runs a fixed built-in ring-3 fixture. It maps a synthetic
2 MiB private file and a one-byte file through the real mmap dispatch, checks
the original data and private writes, changes whole-region permissions without
splitting, protects and unmaps distinct 4 KiB portions, and verifies the
one-byte file has a 4 KiB leaf. It then executes deliberate ring-3 protection
and unmapped-page faults at the exact tested addresses. Successful output:

- NATIVE_MMU_2M_FILE_MAP_SPLIT_4K_SMALL_FILE_PROTECTION_OK
- NATIVE_HUGE_PROBE_OK

The test passed twice in fresh QEMU VMs and released its temporary allocations.
Native Debian wc/od, parallel isolated processes, original Rust fixture,
watchdog, both kernel builds and verify-native passed. This verifies actual
hardware page tables for the bounded native fixture; the existing larger
interpreted Linux ELF application runtime is not yet a native 2 MiB mapping
implementation, and no full LXQt or Chrome speedup is claimed.
