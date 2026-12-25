#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Loopback-only test proxy for already downloaded, signed-index-pinned archives.
Never use this as an internet proxy; tests only. Serves only paths in the
checked-in BasicOS pinned Debian catalog, with exact size/SHA256 checks.
"""
import hashlib
import http.server
import pathlib
import re
import sys
from urllib.parse import urlsplit

root = pathlib.Path(__file__).resolve().parents[1]
cache = pathlib.Path(sys.argv[1])
catalog = {}
for name, path, size, digest in re.findall(
        r'\{"([^"]+)","(pool/[^"]+)","?(\d+)"?,"([0-9a-f]{64})"', 
        (root / "src/debian_catalog.inc").read_text()):
    catalog["/debian/" + path] = (name, int(size), digest)
archives = list(cache.glob("*.deb"))

class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass
    def do_GET(self):
        u = urlsplit(self.path)
        if u.scheme != "http" or u.netloc != "deb.debian.org" or u.query or u.fragment or u.path not in catalog:
            self.send_error(404)
            return
        name, size, digest = catalog[u.path]
        for p in archives:
            if p.name.startswith(name + "_") and p.stat().st_size == size:
                data = p.read_bytes()
                if hashlib.sha256(data).hexdigest() != digest:
                    continue
                self.send_response(200)
                self.send_header("Content-Type", "application/vnd.debian.binary-package")
                self.send_header("Content-Length", str(size))
                self.end_headers()
                self.wfile.write(data)
                print("BASICOS_APT_CACHE_VERIFIED", u.path, size, flush=True)
                return
        self.send_error(404)

if __name__ == "__main__":
    if not catalog:
        raise SystemExit("No pinned catalog entries")
    print("BASICOS_APT_CACHE_READY", len(catalog), flush=True)
    http.server.ThreadingHTTPServer(("127.0.0.1", 39200), Handler).serve_forever()
