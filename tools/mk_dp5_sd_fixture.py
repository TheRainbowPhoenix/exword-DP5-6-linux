#!/usr/bin/env python3
"""Build a disposable SDHC image with a real MBR and supplied FAT12 volume."""
import argparse
from pathlib import Path
import struct
def create(fat):
    if len(fat) % 512 or fat[510:512] != b"\x55\xaa":
        raise ValueError("invalid FAT volume")
    start=2048
    sectors=len(fat)//512
    size=max(8*1024*1024, ((start*512+len(fat)+1048575)//1048576)*1048576)
    disk=bytearray(size)
    if start+sectors>len(disk)//512:
        raise ValueError("partition exceeds SD image")
    ptype=6 if fat[54:62]==b"FAT16   " else 1
    disk[446:462]=struct.pack("<B3sB3sII",0,b"\xfe\xff\xff",ptype,b"\xfe\xff\xff",start,sectors)
    disk[510:512]=b"\x55\xaa"
    disk[start*512:start*512+len(fat)]=fat
    return disk
if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("fat",type=Path);p.add_argument("out",type=Path)
    a=p.parse_args()
    a.out.write_bytes(create(a.fat.read_bytes()))
