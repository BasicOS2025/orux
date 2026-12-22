# SPDX-License-Identifier: GPL-2.0-only
"""Loopback-only BasicOS QEMU gateway. TLS terminates on the host."""
import http.client
import os
import select
import socket
import shutil
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlsplit


def start_gateway():
    upstream = urlsplit(os.environ.get("HTTP_PROXY", ""))
    if (upstream.scheme != "http" or not upstream.hostname or
            upstream.username is not None or upstream.password is not None):
        return None

    class Gateway(BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def do_CONNECT(self):
            host, separator, raw_port = self.path.rpartition(":")
            if not separator or not host or not raw_port.isdigit():
                self.send_error(400)
                return
            port = int(raw_port)
            if not 1 <= port <= 65535 or any(c in host for c in " /@\r\n"):
                self.send_error(400)
                return
            upstream_socket = None
            try:
                upstream_socket = socket.create_connection(
                    (upstream.hostname, upstream.port or 80), timeout=8)
                request = (f"CONNECT {host}:{port} HTTP/1.1\r\n"
                           f"Host: {host}:{port}\r\n"
                           "Proxy-Connection: keep-alive\r\n\r\n").encode("ascii")
                upstream_socket.sendall(request)
                response = bytearray()
                while b"\r\n\r\n" not in response and len(response) < 32768:
                    chunk = upstream_socket.recv(4096)
                    if not chunk:
                        raise OSError("upstream proxy closed CONNECT")
                    response.extend(chunk)
                status = bytes(response).split(b"\r\n", 1)[0].split()
                if len(status) < 2 or status[1] != b"200":
                    self.send_error(502, "upstream CONNECT failed")
                    return
                self.send_response(200, "Connection Established")
                self.end_headers()
                self.wfile.flush()
                upstream_socket.settimeout(None)
                self.connection.settimeout(None)
                self.close_connection = True
                while True:
                    readable, _, _ = select.select(
                        (self.connection, upstream_socket), (), (), 60)
                    if not readable:
                        continue
                    for source in readable:
                        data = source.recv(65536)
                        if not data:
                            return
                        (upstream_socket if source is self.connection else self.connection).sendall(data)
            except (OSError, ValueError):
                if upstream_socket is None:
                    self.send_error(502)
            finally:
                if upstream_socket:
                    upstream_socket.close()

        def do_GET(self):
            if self.path == "http://clock.basicos.invalid/utc":
                data = str(int(time.time())).encode()
                self.send_response(200)
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)
                return
            connection = None
            sent = False
            try:
                url = urlsplit(self.path)
                if (url.scheme not in ("http", "https") or not url.hostname or
                        url.username is not None or url.password is not None or
                        url.port not in (None, 80, 443)):
                    self.send_error(400)
                    return
                secure = url.scheme == "https"
                client = http.client.HTTPSConnection if secure else http.client.HTTPConnection
                connection = client(upstream.hostname, upstream.port or 80, timeout=8)
                target = self.path
                if secure:
                    connection.set_tunnel(url.hostname, url.port or 443)
                    target = url.path or "/"
                    if url.query:
                        target += "?" + url.query
                connection.request("GET", target, headers={"Host": url.netloc,
                                   "Accept-Encoding": "identity", "Connection": "close"})
                response = connection.getresponse()
                self.send_response(response.status)
                for key in ("Location", "Content-Type", "Content-Length"):
                    if response.getheader(key) and not (key == "Content-Length" and response.chunked):
                        self.send_header(key, response.getheader(key))
                self.end_headers()
                sent = True
                shutil.copyfileobj(response, self.wfile)
            except (ValueError, OSError, http.client.HTTPException):
                if not sent:
                    self.send_error(502)
            finally:
                if connection:
                    connection.close()

    server = ThreadingHTTPServer(("127.0.0.1", 0), Gateway)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server
