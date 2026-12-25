#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Local NAT fixture for the real BasicOS E1000 receive burst regression."""
import socket

TOKEN = b"BASICOS_RX_RING_PROBE"
with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as server:
    server.bind(("127.0.0.1", 39184))
    server.settimeout(90)
    payload, peer = server.recvfrom(1024)
    if payload != TOKEN:
        raise SystemExit("Unexpected probe request; no packets sent.")
    for sequence in range(64):
        server.sendto(bytes([sequence]), peer)
    print("HOST_BURST_SENT 64")
