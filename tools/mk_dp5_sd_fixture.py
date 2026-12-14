#!/usr/bin/env python3
"""Build a disposable 8 MiB SDHC image with a real MBR and supplied FAT12 volume."""
import argparse
from pathlib import Path
import struct
def create(fat):
    if len(fat) % 512 or fat[510:512] != b"\x55\xaa":
        raise ValueError("invalid FAT volume")
    start=2048
    sectors=len(fat)//512
    disk=bytearray(8*1024*1024)
    if start+sectors>len(disk)//512:
        raise ValueError("partition exceeds SD image")
    disk[446:462]=struct.pack("<B3sB3sII",0,b"\xfe\xff\xff",1,b"\xfe\xff\xff",start,sectors)
    disk[510:512]=b"\x55\xaa"
    disk[start*512:start*512+len(fat)]=fat
    return disk
if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("fat",type=Path);p.add_argument("out",type=Path)
    a=p.parse_args()
    a.out.write_bytes(create(a.fat.read_bytes()))
