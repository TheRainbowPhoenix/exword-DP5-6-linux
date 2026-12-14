#!/usr/bin/env python3
"""Verify the guest's actual persistent card bytes after QEMU exits."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import tempfile
from mk_dp5_sd_fixture import swap_extent, SWAP_PAGE


def check_writable_extents(old, new, data_start, data_count, swap=False):
    data_begin, data_end = data_start*512, (data_start+data_count)*512
    assert old[:data_begin] == new[:data_begin], "read-only apps/MBR changed"
    if not swap:
        assert old[data_end:] == new[data_end:], "sectors beyond /data changed"
        return
    begin, end = swap_extent(old)
    assert begin >= data_end
    assert old[data_end:begin+SWAP_PAGE] == new[data_end:begin+SWAP_PAGE], "gap or swap header changed"
    assert old[end:] == new[end:], "sectors beyond swap changed"


def verify(original, written, swap=False):
    old = original.read_bytes()
    new = written.read_bytes()
    assert len(old) == len(new) and old[:512] == new[:512], "MBR modified"
    app_start, app_count = struct.unpack_from("<II", old, 454)
    data_start, data_count = struct.unpack_from("<II", old, 470)
    assert app_start and app_count and data_start and data_count
    assert data_start >= app_start + app_count and (data_start + data_count)*512 <= len(new)
    # Only the dedicated data and explicitly opted-in swap payload may change.
    check_writable_extents(old, new, data_start, data_count, swap)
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
            "application_sha256":hashes, "persistent_file_verified":True,
            "swap_partition_allowed":swap}

if __name__ == "__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("original",type=Path)
    p.add_argument("written",type=Path)
    p.add_argument("--swap", action="store_true", help="allow only partition 3 swap payload writes")
    a=p.parse_args()
    print(json.dumps(verify(a.original,a.written,swap=a.swap),indent=2))
    print("DP5 SD HOST PERSISTENCE PASS")
