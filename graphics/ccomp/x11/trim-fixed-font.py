#!/usr/bin/env python3
"""Subset TinyX's pinned 6x13 font to its existing Latin-1 glyphs.

Do not synthesize glyphs or change metrics.  A 256 x 256 encoding table
otherwise makes a single-byte terminal expose 65536 X11 character slots.
"""
import re
import sys
from pathlib import Path

PREFIX="tinyxEmbeddedFixedFont"

def subset(s):
    def array(name):
        m=re.search(r"(static const [^\n]+ "+PREFIX+name+r"\[\] = \{\n)(.*?)(\n\};)",s,re.S)
        if not m:
            raise ValueError("missing fixed font "+name)
        return m
    bitmap=array("Bitmap")
    glyphs=array("Glyphs")
    encoding=array("Encoding")
    oldbitmap=bytes(int(x,16) for x in re.findall(r"0x([0-9a-fA-F]{2})",bitmap[2]))
    oldglyphs=[tuple(map(int,re.findall(r"-?\d+",row))) for row in re.findall(r"\{([^{}]+)\}",glyphs[2])]
    oldencoding=list(map(int,re.findall(r"-?\d+",encoding[2])))
    assert len(oldencoding)==65536 and all(len(g)==10 for g in oldglyphs)
    newbitmap=bytearray()
    newglyphs=[]
    newencoding=[]
    mapping={}
    for i in oldencoding[:256]:
        if i<0:
            newencoding.append(-1)
            continue
        if i not in mapping:
            g=list(oldglyphs[i])
            off,stride,width,height=g[6:]
            assert 0<=off<=len(oldbitmap) and 0<=stride*height<=len(oldbitmap)-off
            mapping[i]=len(newglyphs)
            g[6]=len(newbitmap)
            newbitmap.extend(oldbitmap[off:off+stride*height])
            newglyphs.append(g)
        newencoding.append(mapping[i])
    assert len(newencoding)==256 and all(newencoding[c]>=0 for c in range(32,127))
    def rows(vals,fmt,n):
        return "\n".join("    "+", ".join(fmt(v) for v in vals[i:i+n])+"," for i in range(0,len(vals),n))
    edits=[
        (bitmap,rows(newbitmap,lambda v:f"0x{v:02x}",12)),
        (glyphs,"\n".join("    { "+", ".join(map(str,g))+" }," for g in newglyphs)),
        (encoding,rows(newencoding,str,16)),
    ]
    for m,body in sorted(edits,key=lambda pair:pair[0].start(),reverse=True):
        s=s[:m.start(2)]+body+s[m.end(2):]
    # Keep only the real Latin-1 XLFD aliases; do not advertise a Unicode
    # repertoire which is no longer present in this low-memory profile.
    s=re.sub(r'^    \{ "[^"\n]*iso10646-1", &tinyxEmbeddedFixedFont \},\n','',s,flags=re.M)
    s=s.replace("iso10646-1","iso8859-1")
    pat=r'(const TinyXDecodedFont '+PREFIX+r' = \{\n    "[^"]+", 0, 255, 0, )255, (\d+),'
    m=re.search(pat,s)
    assert m, "missing 16-bit font range"
    default=int(m[2])
    if not 0<=default<256 or newencoding[default]<0:
        default=ord("?")
    s,n=re.subn(pat,lambda m:m[1]+"0, "+str(default)+",",s,count=1)
    assert n==1
    oldbytes=len(oldbitmap)+len(oldencoding)*2
    newbytes=len(newbitmap)+len(newencoding)*2
    print(f"DP5 fixed font: {len(oldglyphs)} -> {len(newglyphs)} glyphs, "
          f"{oldbytes} -> {newbytes} bitmap/encoding bytes")
    return s

if __name__=="__main__":
    p=Path(sys.argv[1])/"dix/embedded-font-data.c"
    p.write_text(subset(p.read_text()))
