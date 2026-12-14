#!/usr/bin/env python3
"""Build a disposable SDHC MBR with read-only apps and optional data FAT."""
import argparse
from pathlib import Path
import struct

SWAP_BYTES = 16 * 1024 * 1024
SWAP_PAGE = 4096


def validate_swap(volume):
    if (len(volume) != SWAP_BYTES or
            volume[SWAP_PAGE-10:SWAP_PAGE] != b"SWAPSPACE2" or
            struct.unpack_from(">III", volume, 1024) != (1, SWAP_BYTES//SWAP_PAGE-1, 0)):
        raise ValueError("expected 16 MiB big-endian, 4 KiB-page Linux swap v1")


def swap_extent(image):
    """Return the validated third partition's byte extent (start, end)."""
    if image[510:512] != b"\x55\xaa" or image[482] != 0x82:
        raise ValueError("missing Linux swap partition 3")
    start, count = struct.unpack_from("<II", image, 486)
    data_start, data_count = struct.unpack_from("<II", image, 470)
    if not data_start or not data_count or start < data_start + data_count or (start+count)*512 > len(image):
        raise ValueError("invalid or overlapping swap partition")
    begin, end = start*512, (start+count)*512
    validate_swap(image[begin:end])
    return begin, end


def create(fat, data=None, swap=None):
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
    if swap is not None:
        if data is None:
            raise ValueError("swap requires the separate data partition")
        validate_swap(swap)
        sectors = len(swap)//512
        parts.append((start, sectors, 0x82, swap))
        start += sectors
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
    p.add_argument("--swap",type=Path,help="preformatted 16 MiB SH swap image")
    a=p.parse_args()
    a.out.write_bytes(create(a.fat.read_bytes(), a.data.read_bytes() if a.data else None,
                             a.swap.read_bytes() if a.swap else None))
