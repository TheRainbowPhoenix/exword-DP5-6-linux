#!/usr/bin/env python3
"""Build a disposable SDHC MBR with read-only apps and optional data FAT."""
import argparse
from pathlib import Path
import struct

def create(fat, data=None):
    volumes = [fat] + ([data] if data is not None else [])
    parts = []
    start = 2048
    for volume in volumes:
        if len(volume) % 512 or volume[510:512] != b"\x55\xaa":
            raise ValueError("invalid FAT volume")
        sectors = len(volume) // 512
        ptype = 6 if volume[54:62] == b"FAT16   " else 1
        parts.append((start, sectors, ptype, volume))
        start = ((start + sectors + 2047) // 2048) * 2048
    disk = bytearray(max(8*1024*1024, start*512))
    for i, (start, sectors, ptype, volume) in enumerate(parts):
        off = 446+i*16
        disk[off:off+16] = struct.pack("<B3sB3sII",0,b"\xfe\xff\xff",ptype,b"\xfe\xff\xff",start,sectors)
        disk[start*512:(start+sectors)*512] = volume
    disk[510:512] = b"\x55\xaa"
    return disk

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("fat",type=Path);p.add_argument("out",type=Path)
    p.add_argument("--data",type=Path)
    a=p.parse_args()
    a.out.write_bytes(create(a.fat.read_bytes(), a.data.read_bytes() if a.data else None))
