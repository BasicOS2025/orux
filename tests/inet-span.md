# IPv4 socket user buffers spanning separate backing pages

The kernel's existing AF_INET syscall paths were requiring physically
contiguous host backing for valid user buffers, which failed with EFAULT
when adjacent virtual 4 KiB pages were committed independently. The
same defect affected scalar TCP read/write/send/recv, the leading
msghdr/iovec argument, and IPv4 sockaddr input.

This change retains the direct network path for contiguous buffers,
snapshots small ABI metadata, and uses bounded temporary buffers only
for fragmented data. The receive path validates writable payload and
address/length metadata before consuming queued data. It preserves
existing TCP partial-return and UDP datagram behavior, MSG_PEEK, and
the ordinary permission checks. It is not a complete Linux networking
ABI rewrite and does not prove that Chrome's real HTTPS navigation
or YouTube playback succeeds.

## Guest fixture

Compile each case with x86-64 Linux glibc and install it in a disposable
BasicOS test image with its real loader and libc. The loopback-only host
uses port 38193, reachable as 10.0.2.2 from QEMU. It sends or checks a
deterministic 768-byte payload; it does not contact any external site.
Cases 0–9 exercise TCP payload, message/vector metadata, peek,
protected-page rejection with valid retry, and sockaddr input.
Cases 10–12 cover UDP atomic sendto, recvfrom address/length metadata
and protected receive followed by retry.

```sh
for n in $(seq 0 12); do
  gcc -O2 -Wall -Wextra -Werror -DCASE=$n tests/inet-span-guest.c -o inet-$n.elf
done
```

Each valid operation must report pass=1 and exit 0, with a matching
host result. The preflight negative is expected to return EFAULT
without changing the first page or consuming the queued datagram/stream.

## Actual paired VM results

V190 production returned EFAULT for all 13 valid operations/retries.
V191 completed all 13 with guest exit 0, exact 768-byte TCP/UDP
data at the host and guest, correct IPv4 peer metadata, and the two
expected EFAULT protection checks. Both protected receives left the
first page unchanged and retained the queued data for the valid retry.
