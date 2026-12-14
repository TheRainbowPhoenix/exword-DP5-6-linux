#!/usr/bin/env python3
"""Check the SH4CC-produced Linux ELF independently of the linker's writer."""
import struct
import sys
from pathlib import Path

data = Path(sys.argv[1]).read_bytes()
assert data[:7] == b"\x7fELF\x01\x02\x01"
kind, machine, version, entry, phoff, shoff, flags, ehsize, phsize, phnum, *_ = \
    struct.unpack_from(">HHIIIIIHHHHHH", data, 16)
assert (kind, machine, version, flags, ehsize, phsize, phnum) == (2, 42, 1, 0x11, 52, 32, 2)
segments = [struct.unpack_from(">8I", data, phoff + i * phsize) for i in range(phnum)]
for ptype, off, addr, phys, filesz, memsz, perms, align in segments:
    assert ptype == 1 and addr == phys and align == 4096
    assert off % align == addr % align == 0
    assert 0x10000 <= addr < 0x80000000 and off + filesz <= len(data)
    assert 0 <= filesz <= memsz and perms in (5, 6)
rx, rw = segments
assert rx[6] == 5 and rw[6] == 6 and rx[1] == 0
assert rx[2] <= entry < rx[2] + rx[4]
assert rx[2] + rx[5] <= rw[2]
assert rw[4] > 0 and rw[5] > rw[4], "test must exercise both initialized data and bss"
print("SH4CC Linux ELF: RX code, RW data/BSS, big endian SH4A no-FPU PASS")
