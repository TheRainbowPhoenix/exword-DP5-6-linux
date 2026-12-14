#!/usr/bin/env python3
"""Inspect MBR/FAT12/16 package metadata independently of the guest."""
import argparse
import json
from pathlib import Path
import struct

def u16(b,i): return struct.unpack_from("<H",b,i)[0]
def u32(b,i): return struct.unpack_from("<I",b,i)[0]
def hash_sector(b):
    assert len(b)==512
    h=2166136261
    for v in b: h=((h^v)*16777619)&0xffffffff
    return f"{h:08x}"

def inspect(image):
    if image[510:512]!=b"\x55\xaa":
        raise ValueError("invalid MBR")
    start,count=struct.unpack_from("<II",image,454)
    if not start or (start+count)*512>len(image):
        raise ValueError("invalid MBR partition")
    fat=memoryview(image)[start*512:(start+count)*512]
    if u16(fat,11)!=512 or fat[510:512]!=b"\x55\xaa":
        raise ValueError("invalid FAT BPB")
    spc,reserved,nfat,entries,sz=fat[13],u16(fat,14),fat[16],u16(fat,17),u16(fat,22)
    if not all((spc,reserved,nfat,entries,sz)):
        raise ValueError("expected FAT12/16")
    root=reserved+nfat*sz
    data=root+(entries*32+511)//512
    def sec(lba):
        b=bytes(fat[lba*512:(lba+1)*512])
        if len(b)!=512: raise ValueError("sector out of volume")
        return b
    r=sec(root)
    dirs=[r[i:i+32] for i in range(0,512,32)]
    d=next(e for e in dirs if e[:11]==b"DP5X11     " and e[11]&16)
    app=data+(u16(d,26)-2)*spc
    a=sec(app)
    names={}
    for i in range(0,512,32):
        e=a[i:i+32]
        if e[0]==0: break
        if e[0]==0xe5 or e[11]&16 or e[11]==0xf: continue
        n=(e[:8].decode("ascii").strip()+"."+e[8:11].decode("ascii").strip())
        names[n]=u32(e,28)
    assert {"BUSYBOX.BIN","CCAPPS.BIN","CCSERVER.BIN"}<=names.keys(),names
    return {"partition_start":start,"partition_sectors":count,
            "bpb_hash":hash_sector(sec(0)),"root_lba":root,"root_hash":hash_sector(r),
            "apps_lba":app,"apps_hash":hash_sector(a),"files":names}

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__);p.add_argument("image",type=Path)
    a=p.parse_args()
    print(json.dumps(inspect(a.image.read_bytes()),indent=2))
