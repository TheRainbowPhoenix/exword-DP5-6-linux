#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""dp5ld: 実ビルドの zImage が、dp5_plan.h の置き場の計算(DP5_ZIMG_TAIL)に収まることを確かめる。
zImage のリンク先(0x8C254000)から、展開スタブの _end とヒープ(misc.c の HEAP_SIZE 0x10000。CONFIG_KERNEL_XZ 以外の圧縮の 0x400000 ではない)の終わりを求め、
ファイルの終わり(物理 0x0C254000 + 大きさ)からの距離が DP5_ZIMG_TAIL 以下であること、zImage + 末尾が stub の置き場の手前に収まることを示す。
usage: python3 -I -X utf8 scripts/check_layout.py --zimage PATH --nm NM_OF_COMPRESSED_VMLINUX [--heap 0x10000]
"""
import argparse
import re
import sys
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ap = argparse.ArgumentParser()
ap.add_argument('--zimage', required=True)
ap.add_argument('--nm', required=True)
ap.add_argument('--heap', default='0x10000')
ap.add_argument('--exqlem', action='store_true')
ap.add_argument('--hardware', choices=['d6600','a8500'])
a = ap.parse_args()
if a.exqlem and a.hardware: ap.error('choose emulator or hardware, not both')
# Read the selected macro definitions, not the first textual branch.
cmd = ['gcc', '-E', '-dM', '-x', 'c']
if a.exqlem:
    cmd.append('-DDP5_EXQLEM=1')
if a.hardware:
    cmd.append('-DDP5_HW_' + a.hardware.upper() + '=1')
t = subprocess.check_output(cmd + [str(ROOT / 'src' / 'dp5_plan.h')], text=True)
g = lambda n: int(re.search(r'#define %s\s+(0x[0-9A-Fa-f]+)u' % n, t).group(1), 16)
zphys, stub, tail, limit = g('DP5_ZIMG_PHYS'), g('DP5_STUB_PHYS'), g('DP5_ZIMG_TAIL'), g('DP5_BAND_LIMIT_PHYS')
size = Path(a.zimage).stat().st_size
end = None
for ln in Path(a.nm).read_text().splitlines():
    p = ln.split()
    if len(p) == 3 and p[2] == '_end':
        end = int(p[0], 16)
if end is None:
    sys.exit('_end が nm に無い')
heap_end = (end & 0x1FFFFFFF) + int(a.heap, 0)
file_end = zphys + size
need = heap_end - file_end
print('zImage 大きさ        : %d (0x%X)' % (size, size))
print('ファイルの終わり(物理): 0x%08X' % file_end)
print('_end(物理)           : 0x%08X' % (end & 0x1FFFFFFF))
print('ヒープの終わり(物理) : 0x%08X' % heap_end)
print('必要な末尾            : 0x%X (%d)' % (need, need))
print('置き場の DP5_ZIMG_TAIL: 0x%X (%d)' % (tail, tail))
print('空き帯の上限まで      : 0x%08X まで %d バイト余る(上限 0x%08X)' % (limit, limit - heap_end, limit))
print('stub の手前まで       : 0x%08X まで %d バイト余る' % (stub, stub - heap_end))
ok = 0x1000 <= size <= stub - zphys - tail and need <= tail and heap_end <= stub
print('判定: %s' % ('OK' if ok else 'NG'))
sys.exit(0 if ok else 1)
