#!/usr/bin/env python3
"""DP5 root RGB565 and core-only X11 profile for pinned TinyX.
Patch a disposable copy, not the upstream checkout.
"""
from pathlib import Path
import sys
p=Path(sys.argv[1])
def patch(path, pairs):
    f=p/path
    s=f.read_text()
    for old,new,count in pairs:
        assert s.count(old)==count,(path,old,s.count(old))
        s=s.replace(old,new)
    f.write_text(s)

patch("include/tinyx-display.h", [
    ("TINYX_MEMORY_DISPLAY_DEPTH 24","TINYX_MEMORY_DISPLAY_DEPTH 16",1),
    ("TINYX_MEMORY_DISPLAY_BITS_PER_PIXEL 32","TINYX_MEMORY_DISPLAY_BITS_PER_PIXEL 16",1),
    ("0x00ff0000","0x0000f800",1),("0x0000ff00","0x000007e0",1),
    ("0x000000ff","0x0000001f",1),
])
patch("kdrive/memory/api.c", [
    ("(uint64_t)framebuffer->width * 4","(uint64_t)framebuffer->width * 2 + 3",1),
    ("(size_t)framebuffer->width * 4","(((size_t)framebuffer->width * 2 + 3) & ~(size_t)3)",2),
])
patch("kdrive/memory/memory.c", [
    ("SIZE_MAX / 4","(SIZE_MAX - 3) / 2",1),
    ("(size_t)config->width * 4","(((size_t)config->width * 2 + 3) & ~(size_t)3)",1),
    ("memoryConfig.strideBytes / 4","memoryConfig.strideBytes / 2",1),
    ("stride / 4","stride / 2",1),
])
# Keep core input, BIG-REQUESTS and XC-MISC. In-process DamageRegister
# remains available independently of the DAMAGE protocol extension.
# Leave XInput enabled until keyboard/focus compatibility is verified.
f=p/"mi/miinitext.c"
s=f.read_text()
for call in [
    "ShapeExtensionInit();", "ShmExtensionInit();", "XTestExtensionInit();",
    "ScreenSaverExtensionInit ();", "SyncExtensionInit();", "DbeExtensionInit();",
    "XFree86BigfontExtensionInit();", "XFixesExtensionInit();",
    "RenderExtensionInit();", "RRExtensionInit();", "ResExtensionInit();",
    "DamageExtensionInit();",
]:
    lines=[line for line in s.splitlines() if line.strip().startswith("if (!no") and line.strip().endswith(call)]
    assert len(lines)==1, call
    s=s.replace(lines[0], "    /* DP5: omit "+call+" */")
f.write_text(s)

# Five simultaneous peers plus server/probe headroom; keep protocol XID bits.
patch("include/misc.h", [("#define MAXCLIENTS\t256","#define MAXCLIENTS\t16",1)])
patch("dix/resource.c", [("#define INITBUCKETS 64","#define INITBUCKETS 16",1),
                         ("#define INITHASHSIZE 6","#define INITHASHSIZE 4",1)])
