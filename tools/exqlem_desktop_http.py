#!/usr/bin/env python3
"""CI-only isolated HTTP server, with precise request timestamps."""
import functools
import http.server
import sys
import time


class Handler(http.server.SimpleHTTPRequestHandler):
    def log_request(self, code="-", size="-"):
        super().log_request(code, size)
        print(f"DP5 HTTP {time.time():.6f} {self.client_address[0]} "
              f"{self.command} {self.path} {code}", flush=True)


if __name__ == "__main__":
    host, port, directory = sys.argv[1:]
    handler = functools.partial(Handler, directory=directory)
    with http.server.ThreadingHTTPServer((host, int(port)), handler) as server:
        server.serve_forever()
