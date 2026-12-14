#!/usr/bin/env python3
"""Build a D01 and stage a disposable installed add-in from libexword format."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil

KEY1 = bytes.fromhex("4272b7b59e308345c3b5415371c49500")
KEY2 = bytes.fromhex("5d5d5d5d5c425c425b285b285a0f5a0f")
APP = "DP5LP"


def d01(out):
    text = (out / "text.bin").read_bytes()
    data = (out / "data.bin").read_bytes()
    symbols = dict((parts[2], int(parts[0], 16))
                   for line in (out / "dp5ld.nm").read_text().splitlines()
                   if len(parts := line.split()) == 3)
    assert symbols["_start"] == 0x70000080
    assert symbols["_data_load"] == 0x70000080 + len(text)
    assert symbols["_data_end"] <= 0x74008000
    assert symbols["_data_end"] - symbols["_data_start"] == len(data)
    header = bytearray(128)
    header[:16] = b"CASIODICPLUGIN10"
    header[16:21] = b"dp5ld"
    header[32:56] = bytes.fromhex("01000000000000004c303030700000007400000000008000")
    assert len(text) + len(data) <= 0x1ff80
    (out / "dp5ld.d01").write_bytes(header + text + data)


def install(source, overlay, package):
    """Match dict_install: 180-byte admini, encrypted HTM, CONTENT/USER.
    Only the disposable mirror overlay changes; preserve valid records.
    """
    raw = (source / "admini.inf").read_bytes()
    if len(raw) % 180:
        raise ValueError("truncated admini.inf")
    dirs = {p.name.casefold(): p for p in source.iterdir() if p.is_dir()}
    rows = []
    ids = []
    for pos in range(0, len(raw), 180):
        row = raw[pos:pos+180]
        name = row[:32].split(b"\0", 1)[0].decode("ascii")
        if not re.fullmatch(r"[A-Za-z0-9_]{5}", name):
            raise ValueError("invalid admini ID")
        if name == APP:
            continue
        folder = dirs.get(name.casefold())
        content = next((p for p in folder.iterdir()
                        if p.is_dir() and p.name.casefold() == "_content"), None) if folder else None
        if content is not None and any(p.is_file() for p in content.rglob("*")):
            rows.append(row)
            ids.append(name)
    if APP.casefold() in dirs:
        raise ValueError("fixture already has DP5LP; use a clean fixture")
    module = (package / "dp5ld.d01").read_bytes()
    kernel = (package / "dp5kern.bin").read_bytes()
    assert module.startswith(b"CASIODICPLUGIN10dp5ld\0")
    # Match the emulator loader's expanded staging band; physical limit is unchanged.
    assert 0x1000 <= len(kernel) <= 0x3df000
    content = overlay / APP / "_CONTENT"
    content.mkdir(parents=True)
    (overlay / APP / "_USER").mkdir()
    for path in package.iterdir():
        data = path.read_bytes()
        if path.suffix.lower() == ".htm":
            assert b"\n" not in data.replace(b"\r\n", b"")
            data = bytes(v ^ KEY2[i % 16] for i, v in enumerate(data))
        (content / path.name).write_bytes(data)
    # libexword-re extracts the registry name from the plain package title.
    title = re.search(rb"<title>([^<]+)</title>", (package / "diction.htm").read_bytes())
    if not title or len(title[1]) >= 132:
        raise ValueError("invalid diction.htm title")
    record = APP.encode().ljust(32, b"\0") + KEY1 + title[1].ljust(132, b"\0")
    (overlay / "admini.inf").write_bytes(b"".join(rows) + record)
    return {"ids": ids + [APP], "kernel_bytes": len(kernel),
            "kernel_sha256": hashlib.sha256(kernel).hexdigest(),
            "d01_sha256": hashlib.sha256(module).hexdigest()}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("command", choices=["d01", "install"])
    parser.add_argument("paths", nargs="+", type=Path)
    args = parser.parse_args()
    if args.command == "d01":
        d01(*args.paths)
    else:
        print(json.dumps(install(*args.paths), indent=2))


if __name__ == "__main__":
    main()
