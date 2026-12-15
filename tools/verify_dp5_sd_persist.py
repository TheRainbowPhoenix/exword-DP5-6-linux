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


def verify(original, written, swap=False, dev=False, js_expected=None):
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
        if dev:
            from exqlem_desktop_dev import C_SOURCE
            source=extract(written,data_start,"HELLO.C",tmp/"hello.c")
            assert source==C_SOURCE.encode(), source
            assert extract(written,data_start,"HELLO.TXT",tmp/"hello.txt")==b"Hello world\n"
            binary=extract(written,data_start,"HELLO.ELF",tmp/"hello.elf")
            assert binary[:6]==b"\x7fELF\x01\x02" and binary[18:20]==b"\x00\x2a", "not a native big-endian SH ELF"
            subprocess.run(["python3",str(Path(__file__).with_name("check_sh4cc_elf.py")),str(tmp/"hello.elf")],check=True)
            assert extract(written,data_start,"F1.TXT",tmp/"f1.txt")==b"new\n"
            print("DP5 TOUCH VI NATIVE SH4CC HELLO ELF AND F1 FILE PASS")
            if js_expected is not None:
                expected=js_expected.read_bytes().strip()
                assert expected.startswith(b"DP5-JS-")
                assert extract(written,data_start,"WEB.TXT",tmp/"web.txt").strip()==expected
                print("DP5 JS NATIVE HTTP NONCE PASS")
                multi=js_expected.with_name("multi-http-expected.txt").read_bytes().strip()
                assert multi.startswith(b"DP5-MULTI-")
                evidence=json.loads(js_expected.with_name("x11-multitask.json").read_text())
                records=extract(written,data_start,"NETLOOP.TXT",tmp/"netloop.txt").splitlines()
                seqs=[]
                for record in records:
                    seq,body=record.split(b" ",1)
                    assert body==multi, record
                    seqs.append(int(seq))
                assert seqs==sorted(set(seqs)), seqs
                assert len(set(seqs)&set(evidence["guest_http_sequences"]))>=2, evidence
                print("DP5 MULTITASK CLOCK DINO BUSYBOX HTTP PERSISTENCE PASS")
    return {"data_partition_lba":data_start, "proof_bytes":8192,
            "application_sha256":hashes, "persistent_file_verified":True,
            "swap_partition_allowed":swap}

if __name__ == "__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("original",type=Path)
    p.add_argument("written",type=Path)
    p.add_argument("--swap", action="store_true", help="allow only partition 3 swap payload writes")
    p.add_argument("--dev", action="store_true", help="require touchscreen-generated native C proof")
    p.add_argument("--js-expected",type=Path)
    a=p.parse_args()
    print(json.dumps(verify(a.original,a.written,swap=a.swap,dev=a.dev,js_expected=a.js_expected),indent=2))
    print("DP5 SD HOST PERSISTENCE PASS")
