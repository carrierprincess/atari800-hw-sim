#!/usr/bin/env python3
"""Serve web/dist with COOP/COEP headers so WebAssembly pthread Web Workers
and SharedArrayBuffer run at full native multi-core speed."""
import http.server
import os
import sys


class COIHandler(http.server.SimpleHTTPRequestHandler):
    def end_headers(self):
        self.send_header("Cross-Origin-Opener-Policy", "same-origin")
        self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
        self.send_header("Cross-Origin-Resource-Policy", "same-origin")
        self.send_header("Cache-Control", "no-cache")
        super().end_headers()


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8800
    bind = sys.argv[2] if len(sys.argv) > 2 else "127.0.0.1"
    dist = os.path.join(os.path.dirname(os.path.abspath(__file__)), "dist")
    os.chdir(dist)
    http.server.ThreadingHTTPServer.allow_reuse_address = True
    with http.server.ThreadingHTTPServer((bind, port), COIHandler) as httpd:
        print(f"Serving {dist} on http://{bind}:{port}/ (COOP/COEP multi-threaded WASM enabled)", flush=True)
        httpd.serve_forever()
