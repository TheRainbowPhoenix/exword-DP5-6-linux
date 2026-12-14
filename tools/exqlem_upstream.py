#!/usr/bin/env python3
"""CI-only DNS, HTTP and TCP services on a separate routed test subnet.
No Internet access, proxying, shell, or forwarded arbitrary requests.
"""
import argparse
import http.server
import json
import socketserver
import struct
import threading

ADDRESS = "198.18.0.2"
GUEST = "192.168.77.2"


def emit(event, **fields):
    print(json.dumps({"event": event, **fields}), flush=True)


def dns_reply(packet, name):
    """Reply to a single conventional A/AAAA query. Never recurse."""
    if len(packet) < 17:
        raise ValueError("short DNS query")
    ident, flags, qd, an, ns, ar = struct.unpack_from("!6H", packet)
    if flags & 0x8000 or flags & 0x7800 or qd != 1:
        raise ValueError("unsupported DNS query")
    pos = 12
    labels = []
    while True:
        if pos >= len(packet):
            raise ValueError("truncated name")
        n = packet[pos]
        pos += 1
        if n == 0:
            break
        if n > 63 or pos + n > len(packet):
            raise ValueError("invalid DNS label")
        labels.append(packet[pos:pos+n].decode("ascii").lower())
        pos += n
    if pos + 4 > len(packet):
        raise ValueError("truncated question")
    qtype, qclass = struct.unpack_from("!HH", packet, pos)
    question = packet[12:pos+4]
    queried = ".".join(labels)
    match = queried == name and qclass == 1
    answer = (b"\xc0\x0c" + struct.pack("!HHIH", 1, 1, 0, 4)
              + bytes((198, 18, 0, 2))) if match and qtype == 1 else b""
    # QR, AA, original RD, no RA; NXDOMAIN for anything outside our name.
    response = struct.pack("!6H", ident, 0x8400 | (flags & 0x0100) |
                           (0 if match else 3), 1, bool(answer), 0, 0)
    return response + question + answer, queried, qtype, bool(answer)


def serve(token, ports=(53, 8081, 2324)):
    name = token + ".dp5.test"

    class DNS(socketserver.BaseRequestHandler):
        def handle(self):
            data, sock = self.request
            try:
                reply, queried, kind, answered = dns_reply(data, name)
            except (ValueError, UnicodeError, struct.error):
                return
            sock.sendto(reply, self.client_address)
            emit("dns", peer=self.client_address[0], name=queried,
                 qtype=kind, answer=ADDRESS if answered else None)

    class HTTP(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            if self.path != "/" + token or self.client_address[0] != GUEST:
                self.send_error(404)
                return
            body = ("DP5 HTTP " + token + "\n").encode()
            self.send_response(200)
            self.send_header("Content-Type", "text/plain")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            emit("http", peer=self.client_address[0], token=token)

        def log_message(self, fmt, *args):
            pass

    class TCP(socketserver.StreamRequestHandler):
        def handle(self):
            self.connection.settimeout(12)
            if self.client_address[0] != GUEST:
                return
            request = self.rfile.readline(128).strip()
            if request == token.encode():
                kind, answer = "tcp", "DP5 TCP "
            elif request == ("TELNET-" + token).encode():
                kind, answer = "telnet", "DP5 TELNET "
            else:
                return
            self.wfile.write((answer + token + "\r\n" if kind == "telnet"
                              else answer + token + "\n").encode())
            self.wfile.flush()
            emit(kind, peer=self.client_address[0], token=token)

    with socketserver.UDPServer((ADDRESS, ports[0]), DNS) as dns, \
         http.server.HTTPServer((ADDRESS, ports[1]), HTTP) as httpd, \
         socketserver.TCPServer((ADDRESS, ports[2]), TCP) as tcp:
        for service in (dns, httpd, tcp):
            threading.Thread(target=service.serve_forever, daemon=True).start()
        emit("ready", address=ADDRESS, name=name,
             ports=[service.server_address[1] for service in (dns, httpd, tcp)])
        threading.Event().wait()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("token")
    args = parser.parse_args()
    if not args.token or any(c not in "0123456789abcdef" for c in args.token):
        parser.error("invalid token")
    serve(args.token)
