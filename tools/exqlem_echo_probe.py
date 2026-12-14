#!/usr/bin/env python3
"""Verify binary-safe TCP echo using a new payload for each guest server."""
import argparse
import hashlib
import json
import secrets
import socket
import time


def echo(host, port, deadline):
    while time.monotonic() < deadline:
        try:
            sock = socket.create_connection((host, port), timeout=3)
            break
        except OSError:
            time.sleep(.25)
    else:
        raise RuntimeError(f"server {host}:{port} not ready")
    # Include every byte value, plus random bytes, with a length that
    # spans multiple USB transfers. Verify all bytes, not a greeting.
    payload = bytes(range(256)) + secrets.token_bytes(1287)
    with sock:
        sock.settimeout(15)
        sock.sendall(payload)
        sock.shutdown(socket.SHUT_WR)
        response = bytearray()
        while True:
            part = sock.recv(4096)
            if not part:
                break
            response.extend(part)
            if len(response) > len(payload):
                raise RuntimeError("excess echo data")
        assert response == payload, (port, len(response), len(payload))
        return {"port": port, "peer": host, "local": sock.getsockname()[0],
                "bytes": len(payload), "sha256": hashlib.sha256(payload).hexdigest(),
                "status": "passed"}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", default="192.168.77.2")
    parser.add_argument("--ports", nargs="+", type=int, default=[9090, 9091])
    parser.add_argument("--wait", type=int, default=120)
    args = parser.parse_args()
    for port in args.ports:
        print(json.dumps(echo(args.host, port, time.monotonic() + args.wait)),
              flush=True)


if __name__ == "__main__":
    main()
