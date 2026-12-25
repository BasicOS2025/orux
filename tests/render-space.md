# On-demand scheduled address-space metadata

32 scheduled process slots previously embedded a full address-space
metadata structure, even when unused. Allocate each structure from the
bounded physical pool when a process really starts; keep it alive while
the PID is live or an unreaped zombie, and return it when the process
is reaped or the next root invocation clears abandoned slots. Two
emergency structures preserve limited recovery operation without the
shared pool.

x86-64 exec.o BSS decreased from 66,879,424 to 43,980,832 bytes
(22,898,592 bytes, about 21.8 MiB). Linked kernel BSS is 97,165,312
bytes, not total graphical desktop usage.

On real QEMU with 4096 MiB, two consecutive tests each ran two
rounds of four concurrent exec children, nested forks with private-page
isolation, replacement exec of the same PID into a separate ELF,
waitid WNOWAIT and waitpid reaping; peak eight metadata structures,
5984 KiB dynamic, zero live after each run. Signal/kill and group-wait,
epoll fork/dup, IPv4 fork/dup/reuse and tmp snapshot tests also passed.
On a real 768 MiB guest, two rounds of a single scheduled child,
nested fork, replacement exec and reaping passed, peak two structures,
1496 KiB dynamic and zero live. Both kernel builds and verify-native
passed. Full LXQt and Chrome are separate runtime verification gates.
