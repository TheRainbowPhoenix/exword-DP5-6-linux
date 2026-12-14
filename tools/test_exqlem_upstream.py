#!/usr/bin/env python3
"""Independent wire-format regression checks for the isolated DNS service."""
import http.client
import json
from pathlib import Path
import select
import socket
import struct
import subprocess
import sys
import unittest

from exqlem_upstream import dns_reply


def query(name, kind=1):
    return (struct.pack("!6H", 0x1234, 0x0100, 1, 0, 0, 0)
            + b"".join(bytes((len(part),)) + part.encode("ascii")
                       for part in name.split("."))
            + b"\0" + struct.pack("!HH", kind, 1))


class DNSWireTests(unittest.TestCase):
    def test_a(self):
        packet = query("a1b2c3.dp5.test")
        reply, name, kind, answered = dns_reply(packet, "a1b2c3.dp5.test")
        self.assertEqual(struct.unpack_from("!6H", reply), (0x1234, 0x8500, 1, 1, 0, 0))
        self.assertEqual(reply[12:len(packet)], packet[12:])
        self.assertEqual(reply[len(packet):], bytes.fromhex("c00c00010001000000000004c6120002"))
        self.assertEqual((name, kind, answered), ("a1b2c3.dp5.test", 1, True))

    def test_aaaa_empty(self):
        reply, _, _, answered = dns_reply(query("a1b2c3.dp5.test", 28), "a1b2c3.dp5.test")
        self.assertFalse(answered)
        self.assertEqual(struct.unpack_from("!6H", reply), (0x1234, 0x8500, 1, 0, 0, 0))

    def test_no_recursion(self):
        reply, _, _, answered = dns_reply(query("example.org"), "a1b2c3.dp5.test")
        self.assertFalse(answered)
        self.assertEqual(struct.unpack_from("!6H", reply), (0x1234, 0x8503, 1, 0, 0, 0))

    def test_malformed(self):
        with self.assertRaises(ValueError):
            dns_reply(query("a1b2c3.dp5.test")[:-2], "a1b2c3.dp5.test")


class ServiceTests(unittest.TestCase):
    def test_live_loopback_services(self):
        # Ephemeral ports avoid requiring root or conflicting with host DNS.
        # Only the bind/peer addresses are different from the CI service.
        code = ('import exqlem_upstream as m; '
                'm.ADDRESS=m.GUEST="127.0.0.1"; m.serve("a1b2c3", (0,0,0))')
        proc = subprocess.Popen([sys.executable, "-u", "-c", code],
                                cwd=Path(__file__).resolve().parent,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                text=True)
        try:
            self.assertTrue(select.select([proc.stdout], [], [], 5)[0],
                            "service failed to start")
            ready = json.loads(proc.stdout.readline())
            self.assertEqual(ready["event"], "ready")
            dns, http_port, tcp = ready["ports"]
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
                sock.settimeout(3)
                packet = query("a1b2c3.dp5.test")
                sock.sendto(packet, ("127.0.0.1", dns))
                self.assertEqual(sock.recv(512), dns_reply(packet, "a1b2c3.dp5.test")[0])
            conn = http.client.HTTPConnection("127.0.0.1", http_port, timeout=3)
            try:
                conn.request("GET", "/a1b2c3")
                reply = conn.getresponse()
                self.assertEqual(reply.status, 200)
                self.assertEqual(reply.read(), b"DP5 HTTP a1b2c3\n")
            finally:
                conn.close()
            for request, expected in ((b"a1b2c3\n", b"DP5 TCP a1b2c3\n"),
                                      (b"TELNET-a1b2c3\r\n", b"DP5 TELNET a1b2c3\r\n")):
                with socket.create_connection(("127.0.0.1", tcp), timeout=3) as sock:
                    sock.sendall(request)
                    with sock.makefile("rb") as stream:
                        self.assertEqual(stream.readline(), expected)
        finally:
            proc.terminate()
            proc.communicate(timeout=5)


if __name__ == "__main__":
    unittest.main()
