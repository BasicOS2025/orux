#!/usr/bin/env python3
"""Bounded local TCP compatibility fixture; not an external network test."""
import socket
import struct
import time

def main():
    with socket.socket() as listener:
        listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        listener.bind(("127.0.0.1", 38199))
        listener.listen(8)
        listener.settimeout(30)
        received = []
        for _ in range(5):
            conn, _ = listener.accept()
            with conn:
                conn.settimeout(15)
                data = conn.recv(1)
                if len(data) != 1:
                    raise RuntimeError("missing fixture request")
                mode = data[0]
                received.append(mode)
                conn.sendall(bytes([mode ^ 0x55]))
                time.sleep(.5)
                if mode == 5:
                    conn.sendall(b"ABC")
                    time.sleep(.5)
                if mode in (2, 4, 5):
                    conn.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER,
                                    struct.pack("ii", 1, 0))
                else:
                    conn.shutdown(socket.SHUT_WR)
        if sorted(received) != [1, 2, 3, 4, 5]:
            raise RuntimeError(f"unexpected requests {received}")
        print("STREAM_FIXTURE_HOST_OK", received)

if __name__ == "__main__":
    main()
