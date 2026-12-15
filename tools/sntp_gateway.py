#!/usr/bin/env python3
"""Isolated SNTP fixture and optional trusted upstream UDP relay.

The default fixture returns host CLOCK_REALTIME (not NIST-certified).
With --upstream, relay the request unchanged to a real NTP server and
accept only a matching reply from the connected upstream socket.
"""
import argparse
import json
import selectors
import socket
import struct
import time

NTP_EPOCH = 2208988800


def stamp(epoch):
    sec, ns = divmod(epoch, 10**9)
    return struct.pack("!II", (sec + NTP_EPOCH) & 0xffffffff,
                       (ns << 32) // 10**9)


def reply(request, epoch_ns):
    if len(request) != 48 or request[0] & 7 != 3 or (request[0] >> 3) & 7 not in (3, 4):
        return None
    packet = bytearray(48)
    packet[0] = 0x24
    packet[1] = 2
    packet[2] = 4
    packet[3] = 0xec
    packet[12:16] = b"HOST"
    packet[16:24] = stamp(epoch_ns)
    packet[24:32] = request[40:48]
    packet[32:40] = stamp(epoch_ns)
    packet[40:48] = stamp(epoch_ns)
    return bytes(packet)


def relay(request, upstream):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        sock.settimeout(4)
        sock.connect((upstream, 123))
        sock.send(request)
        response = sock.recv(2048)
        if len(response) < 48 or response[24:32] != request[40:48] or response[0] & 7 != 4:
            raise ValueError("unmatched upstream reply")
        return response


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--bind", default="192.168.77.1")
    p.add_argument("--port", type=int, default=123)
    p.add_argument("--upstream", help="e.g. time.nist.gov; no host-clock fallback")
    p.add_argument("--test-seed-port", type=int)
    args = p.parse_args()
    with selectors.DefaultSelector() as sel:
        for port in [args.port] + ([args.test_seed_port] if args.test_seed_port else []):
            sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            sock.bind((args.bind, port))
            sel.register(sock, selectors.EVENT_READ, port)
        print(json.dumps({"event":"ready","bind":args.bind,"port":args.port,
                          "upstream":args.upstream,"seed_port":args.test_seed_port}),flush=True)
        while True:
            for key, _ in sel.select():
                sock, port = key.fileobj, key.data
                req, peer = sock.recvfrom(2048)
                now = time.time_ns()
                if len(req) != 48 or req[0] & 7 != 3:
                    continue
                try:
                    if port == args.test_seed_port:
                        source = "test-seed"
                        response = reply(req, 946684800 * 10**9)
                    elif args.upstream:
                        source = args.upstream
                        response = relay(req, args.upstream)
                    else:
                        source = "host-clock"
                        response = reply(req, now)
                    if response is None:
                        continue
                    sock.sendto(response, peer)
                    print(json.dumps({"event":"reply","peer":peer[0],"port":port,
                         "source":source,"host_epoch":now / 10**9,
                         "transmit_ntp":struct.unpack("!I",response[40:44])[0],
                         "origin":req[40:48].hex()}),flush=True)
                except (OSError,ValueError) as exc:
                    print(json.dumps({"event":"error","error":str(exc)}),flush=True)


if __name__ == "__main__":
    main()

