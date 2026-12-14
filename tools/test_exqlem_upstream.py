#!/usr/bin/env python3
"""Independent wire-format regression checks for the isolated DNS service."""
import struct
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


if __name__ == "__main__":
    unittest.main()
