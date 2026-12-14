#!/usr/bin/env python3
"""Encode a disposable FAT12/16 image as synthetic read-only Fugue records.

Not an installable Casio volume: no erase counts, payload CRC or write
support. Only the metadata and DATA record geometry used by Linux's
read-only parser are generated. Never write this image to a real device.
"""
import argparse
from pathlib import Path
import struct

SECTOR = 0x20000
PAGE = 0x1000
META = 0x1f000
SLOTS = 30
MAX_SECTORS = 24  # 3 MiB emulator fixture window, not Linux RAM

def ecc(record):
    columns = (0x15, 0x16, 0x19, 0x1a, 0x25, 0x26, 0x29, 0x2a)
    parity = row = inverse = 255
    for i, v in enumerate(record[:37]):
        for k, col in enumerate(columns):
            if (v >> k) & 1:
                parity ^= col
        if bin(v).count("1") & 1:
            row ^= i
            inverse ^= i ^ 255
    pairs = [
        sum(((inverse >> (4*k+j)) & 1) << (2*j) |
            ((row >> (4*k+j)) & 1) << (2*j+1) for j in range(4))
        for k in range(2)
    ]
    return bytes([parity | 0xc0, *pairs])

def encode(fat):
    if not fat or len(fat) % 512 or fat[510:512] != b"\x55\xaa":
        raise ValueError("not a sector-aligned FAT image")
    clusters = (len(fat) + PAGE - 1) // PAGE
    sectors = (clusters + SLOTS - 1) // SLOTS
    if sectors > MAX_SECTORS:
        raise ValueError("Fugue fixture does not fit the emulator-only 3 MiB window")
    raw = bytearray(b"\xff") * (sectors * SECTOR)
    for logical in range(clusters):
        sector, index = divmod(logical, SLOTS)
        slot = index + 1
        data = fat[logical*PAGE:(logical+1)*PAGE]
        start = sector*SECTOR + slot*PAGE
        raw[start:start+len(data)] = data
        m = bytearray(b"\xff") * 64
        struct.pack_into(">BBIH", m, 0, 0x11, 0x0f, 0xfffffffe, logical)
        m[34:37] = b"ZZZ"
        m[37:40] = ecc(m)
        start = sector*SECTOR + META + slot*64
        raw[start:start+64] = m
    return raw

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("fat", type=Path)
    p.add_argument("out", type=Path)
    args = p.parse_args()
    raw = encode(args.fat.read_bytes())
    args.out.write_bytes(raw)
    print(len(raw) // SECTOR)

if __name__ == "__main__":
    main()
