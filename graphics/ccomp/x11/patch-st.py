#!/usr/bin/env python3
"""Small target patch for upstream pre-Xft st (2010), no new terminal engine."""
from pathlib import Path
import sys
import re
p=Path(sys.argv[1])
s=(p/"config.def.h").read_text()
s=re.sub(r'^#define FONT .*$', '#define FONT "fixed"', s, flags=re.M)
s=re.sub(r'^#define BOLDFONT .*$', '#define BOLDFONT "fixed"', s, flags=re.M)
s=s.replace('#define TNAME "st-256color"', '#define TNAME "vt100"')
s=s.replace('"black"', '"#000000"').replace('"#888a85"', '"#eeeeee"')
(p/"config.h").write_text(s)
s=(p/"st.c").read_text()
def replace(a,b):
    global s
    assert s.count(a)==1,a
    s=s.replace(a,b)
replace("tnew(80, 24);", "tnew(32, 18);")
replace("h->flags = add ?", "if (!h) return;\n\th->flags = add ?")
replace("col = xw.bufw / xw.cw;", "col = MAX(1, xw.bufw / xw.cw);")
replace("row = xw.bufh / xw.ch;", "row = MAX(1, xw.bufh / xw.ch);")
a=s.index("void\nxloadcols(void) {")
b=s.index("\n}\n",a)+2
s=s[:a]+'''void
xloadcols(void) {
    Visual *v = DefaultVisual(xw.dis, xw.scr);
    int i, r, g, b;
    if(v->red_mask != 0xff0000 || v->green_mask != 0xff00 ||
       v->blue_mask != 0xff) die("DP5 st requires RGB888 TrueColor\\n");
    for(i=0;i<16;i++) dc.col[i]=strtoul(colorname[i]+1,NULL,16);
    for(r=0;r<6;r++) for(g=0;g<6;g++) for(b=0;b<6;b++)
        dc.col[i++]=((r?55+40*r:0)<<16)|((g?55+40*g:0)<<8)|(b?55+40*b:0);
    for(r=0;r<24;r++) dc.col[i++]=(8+10*r)*0x10101;
}'''+s[b:]
replace("else\n\t\ttputs(buf, ret);", "else if(ret == 0)\n\t\texit(0);\n\telse\n\t\ttputs(buf, ret);")
replace("if(select(MAX(xfd, cmdfd)+1, &rfd, NULL, NULL, NULL) < 0) {",
        "struct timeval tv = {0,0};\n\t\tif(select(MAX(xfd, cmdfd)+1, &rfd, NULL, NULL, XPending(xw.dis) ? &tv : NULL) < 0) {")
# The terminal already retains its entire character grid and redraws on
# Expose/ConfigureNotify. Draw into its window; avoid a second server pixmap
# for each terminal. Keep the BORDER offsets formerly supplied by XCopyArea.
pixmap = "xw.buf = XCreatePixmap(xw.dis, xw.win, xw.bufw, xw.bufh, XDefaultDepth(xw.dis, xw.scr));"
assert s.count(pixmap) == 2
s = s.replace(pixmap, "xw.buf = xw.win;")
replace("XFreePixmap(xw.dis, xw.buf);", "")
copy = "XCopyArea(xw.dis, xw.buf, xw.win, dc.gc, 0, 0, xw.bufw, xw.bufh, BORDER, BORDER);"
assert s.count(copy) == 2
s = s.replace(copy, "")
replace("x1 * xw.cw, y1 * xw.ch,", "BORDER + x1 * xw.cw, BORDER + y1 * xw.ch,")
replace("int winx = x*xw.cw, winy = y*xw.ch + dc.font->ascent,", "int winx = BORDER + x*xw.cw, winy = BORDER + y*xw.ch + dc.font->ascent,")
replace("XRectangle r = { x * xw.cw, y * xw.ch, xw.cw, xw.ch };", "XRectangle r = { BORDER + x * xw.cw, BORDER + y * xw.ch, xw.cw, xw.ch };")
replace("XFillRectangle(xw.dis, xw.buf, dc.gc, 0, 0, xw.bufw, xw.bufh);", "XFillRectangle(xw.dis, xw.buf, dc.gc, 0, 0, xw.w, xw.h);")
(p/"st.c").write_text(s)
