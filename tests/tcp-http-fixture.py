#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Loopback-only deterministic HTTP/JS and original silent VP9 test fixture.
Run on the QEMU host, then execute tests/tcp-http-keepalive.c in BasicOS
with QEMU user networking (guest host alias 10.0.2.2:39185).
The HTML is also usable from actual Chrome. Requests alone are not success:
the JS validates every payload byte; video=12 requires rendered callbacks.
"""
import http.server
import pathlib
import re
import time
from urllib.parse import urlsplit

root = pathlib.Path(__file__).with_name("fixtures")
assets = {
    "/": ((root / "basic-http-probe.html").read_bytes(), "text/html; charset=utf-8"),
    "/payload.bin": (bytes((i * 17 + 9) & 255 for i in range(65536)), "application/octet-stream"),
    "/probe.webm": ((root / "basic-http-probe.webm").read_bytes(), "video/webm"),
}

class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(self, *args):
        pass
    def do_GET(self):
        url = urlsplit(self.path)
        if url.path == "/result" and url.query in ("http=ok", "video=12"):
            print("BASICOS_LOCAL_BROWSER_RESULT", url.query, flush=True)
            self.send_response(204)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if url.path == "/delay":
            time.sleep(0.6)
            self.send_response(200)
            self.send_header("Content-Length", "1")
            self.end_headers()
            try:
                self.wfile.write(b"x")
            except (BrokenPipeError, ConnectionResetError):
                pass
            return
        if url.path not in assets:
            self.send_error(404)
            return
        data, mime = assets[url.path]
        start, end = 0, len(data) - 1
        requested = self.headers.get("Range")
        if requested:
            match = re.fullmatch(r"bytes=(\d+)-(\d*)", requested)
            if not match:
                self.send_error(416)
                return
            start = int(match[1])
            end = min(end, int(match[2])) if match[2] else end
            if start > end:
                self.send_error(416)
                return
        self.send_response(206 if requested else 200)
        self.send_header("Content-Type", mime)
        self.send_header("Accept-Ranges", "bytes")
        self.send_header("Content-Length", str(end - start + 1))
        if requested:
            self.send_header("Content-Range", f"bytes {start}-{end}/{len(data)}")
        self.end_headers()
        try:
            self.wfile.write(data[start:end + 1])
            self.wfile.flush()
            print("BASICOS_LOCAL_BROWSER_GET", url.path, end - start + 1, flush=True)
        except (BrokenPipeError, ConnectionResetError):
            pass

if __name__ == "__main__":
    http.server.ThreadingHTTPServer(("127.0.0.1", 39185), Handler).serve_forever()
