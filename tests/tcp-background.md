# Transport progress while applications are busy

The kernel must acknowledge transport packets, service nonblocking connect
deadlines and retransmit unacknowledged data even when an application is
not polling its socket. Use `tests/tcp-background.c` to verify peer data
and FIN are acknowledged while the application deliberately spends eight
seconds without any socket syscall.

1. Compile the guest probe with the usual Linux x86-64 ELF toolchain and
   install it in the BasicOS test disk.
2. Start a loopback listener on the QEMU host at TCP port 38165. On receipt
   of byte X, send exactly DATA, then half-close the send side. Keep the
   socket open until the guest closes.
3. Use QEMU's filter-dump on the guest NAT interface (`maxlen=64`) to
   record packet headers. Run the probe from BasicOS.
4. The guest must report both TCP_BACKGROUND_IDLE_BEGIN and
   TCP_BACKGROUND_DATA_AND_EOF_OK, exit 0, and the packet trace must show
   the guest ACK covering the peer FIN before TCP_BACKGROUND_IDLE_END.
   The ACK should occur promptly after FIN, not after the idle interval.
   Validate the sequence number and port, not merely the presence of ACKs.

Real QEMU 1 GiB test: previous kernel FIN-to-ACK was 8.080 s; the
20 ms cadence candidate measured 0.043 s (same eight-second workload).
Both guests read all four bytes, observed EOF and exited 0. Existing real
TCP keepalive test still sent and received three probes and transferred
its final payload; existing HTTP persistent connection test verified
65,536 and 77,186 byte response hashes. These are transport-level
regressions, not proof that Google HTTPS or Chrome page rendering works.
