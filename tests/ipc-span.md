# Fragmented virtual pages in local IPC

Linux syscall buffers are virtual address ranges, not necessarily one contiguous
host allocation. Large reserved address spaces with separately committed pages
were returning `EFAULT` for valid local socket, Wayland and eventfd buffers.

The fixture reserves 64 MiB at a high virtual address and commits two adjacent
4 KiB pages independently. It tests payloads, iovec and msghdr metadata,
SCM_RIGHTS control data, stream and sequenced-packet sockets, peek, vector I/O
and eight-byte eventfd values crossing their page boundary. It changes pages to
PROT_NONE for two negative receive tests, then checks that valid retry still
receives the exact data and transferred descriptor. User-space fixture copies
use volatile byte loops so unrelated instruction-emulator behavior does not
mask the syscall checks.

## Reproduce

Compile with the Linux x86-64 glibc toolchain, then put the ELF at
`/apps/ipc-span.elf` in a disposable BasicOS test disk with the matching
dynamic loader and glibc:

```sh
gcc -O2 -Wall -Wextra -Werror tests/ipc-span-guest.c -o ipc-span.elf
```

Boot the BasicOS ISO in QEMU with 2 GiB RAM, two vCPUs, the test disk and
serial console; at the BasicOS shell, run:

```text
run /apps/ipc-span.elf
```

The V188 production baseline failed all 15 valid operations with errno 14
and correctly rejected both protected-page operations (guest exit 32).
The V189 candidate passed all 17 checks with zero failures and guest exit 0
on the same test image. Exact payloads and descriptor identity are checked;
the two deliberate protection failures must remain EFAULT.

The fix preserves contiguous-memory fast paths, validates fragmented page
permissions before queue/descriptor changes, snapshots syscall metadata,
and uses bounded copies when contiguous access is unavailable. It applies
to AF_UNIX/Wayland local messages and ordinary local/vector/eventfd I/O.
It does not claim to fix all virtual-memory consumers or to establish
successful Chrome HTTPS rendering.
