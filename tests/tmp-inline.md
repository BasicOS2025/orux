# Smaller temporary-file slots and reusable proc snapshots

Each of the 1024 temporary file slots previously reserved a fixed 16 KiB
inline buffer. Keep a 4 KiB inline buffer and use the existing bounded
physical file backing for larger files. Large anonymous /proc snapshots
also prefer the reusable pool rather than repeatedly reducing the
process's monotonic allocation window. Discard failed snapshots and
check descriptor availability before allocating them. A 1 MiB low
pool is available when a small recovery guest has at least 32 MiB
of executable arena; larger guests retain their existing reservations.

The x86-64 exec.o BSS decreased by 12,582,912 bytes (12 MiB);
linked kernel BSS is 120,066,048 bytes. Real QEMU at 4096 MiB and
192 MiB ran three cycles of 32 files with 4095/4096/4097/12289-byte
payloads, verified unlinked-open descriptor contents, and read a real
8903-byte /proc/self/maps snapshot 12 times with an unchanged guest
process allocation gap. Shared 64 KiB-to-256 KiB mapped-file growth
passed at both memory sizes. The 4096 MiB guest also passed persistent
temporary files across root launches, hardlinks, memfd growth,
private tmp mapping, proc mounts, UNIX socket timeout tests and both
kernel/host verify-native builds.

The preexisting shared-tmp-mremap fork/pipe test exits 20 on both
V136 and V137 in this fixture (child read EAGAIN, parent EPIPE).
It is not counted as a pass or a new V137 regression. These results
do not establish total desktop RAM consumption or full LXQt startup.
