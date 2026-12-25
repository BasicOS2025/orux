# On-demand IPv4 endpoint backing

An idle socket descriptor no longer embeds the 24 KiB TCP/UDP endpoint
and data queues. Only AF_INET sockets allocate an endpoint, using the
existing page-granular bounded pool. The last close releases the
endpoint and its transport port. Root-exit cleanup also releases
forgotten endpoints. Two static emergency endpoints retain limited
network functionality on small guests without the dynamic page pool;
additional allocations return ENOMEM rather than corrupting state.

In the x86-64 build, exec.o BSS decreased from 92,061,344 to 79,462,336
bytes (12,599,008 bytes, approximately 12.0 MiB). The total linked
kernel BSS is 132,648,960 bytes, not a measured total LXQt idle figure.

Real QEMU tests with 4096 MiB RAM ran the same 40-socket guest twice:
TCP/UDP bind, getsockname, SO_TYPE, dup, fork, descriptor and port
reuse, and eight intentionally unclosed descriptors.
Both exited zero with peak 1120 KiB dynamically allocated and zero
live endpoints after cleanup. A real UDP echo and local TCP HTTP
request/reply each exited zero, peak 28 KiB and zero live endpoints.
The 192 MiB recovery guest tested the two static endpoints, deliberate
allocation exhaustion, close/reuse and root cleanup twice, peak two
endpoints and zero dynamically allocated KiB, zero live endpoints.
Both kernel architectures and verify-native passed. This is network
layer verification, not a claim that Chrome or full LXQt has passed
at 192 MiB or that the 64 MiB desktop goal has been met.
