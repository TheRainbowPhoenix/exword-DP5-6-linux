#!/usr/bin/env python3
"""Verify the guest's actual persistent card bytes after QEMU exits."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import tempfile

def verify(original, written):
    old = original.read_bytes()
    new = written.read_bytes()
    assert len(old) == len(new) and old[:512] == new[:512], "MBR modified"
    app_start, app_count = struct.unpack_from("<II", old, 454)
    data_start, data_count = struct.unpack_from("<II", old, 470)
    assert app_start and app_count and data_start and data_count
    assert data_start >= app_start + app_count and (data_start + data_count)*512 <= len(new)
    # Firmware's empty CASIO directory is already in the original fixture.
    # Nothing outside the dedicated writable partition may change.
    assert old[:data_start*512] == new[:data_start*512], "read-only apps/MBR changed"
    assert old[(data_start+data_count)*512:] == new[(data_start+data_count)*512:], "sectors beyond /data changed"
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        def extract(image, lba, path, target):
            subprocess.run(["mcopy", "-i", f"{image}@@{lba*512}", f"::{path}", str(target)],
                           check=True)
            return target.read_bytes()
        hashes = {}
        for name in ("BUSYBOX.BIN", "CCAPPS.BIN", "CCSERVER.BIN"):
            before = extract(original, app_start, f"DP5X11/{name}", tmp / ("old-"+name))
            after = extract(written, app_start, f"DP5X11/{name}", tmp / ("new-"+name))
            assert before == after, f"application modified: {name}"
            hashes[name] = hashlib.sha256(after).hexdigest()
        assert extract(written, data_start, "PROOF.BIN", tmp / "proof.bin") == bytes(8192)
        assert extract(written, data_start, "PROOF.TXT", tmp / "proof.txt") == b"DP5 persistent storage\n"
    return {"data_partition_lba":data_start, "proof_bytes":8192,
            "application_sha256":hashes, "persistent_file_verified":True}

if __name__ == "__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("original",type=Path)
    p.add_argument("written",type=Path)
    a=p.parse_args()
    print(json.dumps(verify(a.original,a.written),indent=2))
    print("DP5 SD HOST PERSISTENCE PASS")
