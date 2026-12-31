#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Antoine Durand
"""http.server that honours "Range: bytes=a-b". Usage: range_server.py PORT DIR

Paths under /norange/ serve the same files without range support. The first two
requests under /drops/ get no answer, the connection just closes."""
import http.server
import os
import re
import sys


def load(directory):
    files = {}
    for entry in os.scandir(directory):
        if entry.is_file():
            with open(entry.path, "rb") as f:
                files[entry.name] = f.read()
    return files


# Read once at startup, so a request can only name a file of DIR.
FILES = load(sys.argv[2])


drops_left = [None, None]


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def do_GET(self):
        if self.path.startswith("/drops/") and drops_left:
            drops_left.pop()
            self.close_connection = True
            return
        whole_only = self.path.startswith("/norange/")
        data = FILES.get(self.path.rsplit("/", 1)[-1])
        if data is None:
            self.send_error(404)
            return
        m = re.match(r"bytes=(\d+)-(\d+)$", self.headers.get("Range", ""))
        if m and not whole_only:
            a, b = int(m[1]), int(m[2])
            if a >= len(data):
                self.send_response(416)
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            part = data[a : b + 1]
            self.send_response(206)
            self.send_header("Content-Range", f"bytes {a}-{a + len(part) - 1}/{len(data)}")
        else:
            part = data
            self.send_response(200)
        self.send_header("Content-Length", str(len(part)))
        self.end_headers()
        try:
            self.wfile.write(part)
        except OSError:
            pass

    def log_message(self, *args):
        pass


http.server.ThreadingHTTPServer(("127.0.0.1", int(sys.argv[1])), Handler).serve_forever()
