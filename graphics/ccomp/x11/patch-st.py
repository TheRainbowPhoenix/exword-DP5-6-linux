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
s=s[:a]+'''static unsigned long
dp5_pixel(Visual *v, unsigned long rgb) {
    if(v->red_mask == 0xf800 && v->green_mask == 0x07e0 && v->blue_mask == 0x001f)
        return ((rgb >> 8) & 0xf800) | ((rgb >> 5) & 0x07e0) | ((rgb >> 3) & 0x001f);
    if(v->red_mask == 0xe0 && v->green_mask == 0x1c && v->blue_mask == 0x03)
        return ((rgb >> 16) & 0xe0) | ((rgb >> 11) & 0x1c) | ((rgb >> 6) & 0x03);
    if(v->red_mask == 0xff0000 && v->green_mask == 0xff00 && v->blue_mask == 0xff)
        return rgb;
    die("DP5 st unsupported TrueColor visual\\n");
    return 0;
}
void
xloadcols(void) {
    Visual *v = DefaultVisual(xw.dis, xw.scr);
    int i, r, g, b;
    for(i=0;i<16;i++) dc.col[i]=dp5_pixel(v,strtoul(colorname[i]+1,NULL,16));
    for(r=0;r<6;r++) for(g=0;g<6;g++) for(b=0;b<6;b++)
        dc.col[i++]=dp5_pixel(v,((r?55+40*r:0)<<16)|((g?55+40*g:0)<<8)|(b?55+40*b:0));
    for(r=0;r<24;r++) dc.col[i++]=dp5_pixel(v,(8+10*r)*0x10101);
}'''+s[b:]
replace("else\n\t\ttputs(buf, ret);", "else if(ret == 0)\n\t\texit(0);\n\telse\n\t\ttputs(buf, ret);")
replace("if(select(MAX(xfd, cmdfd)+1, &rfd, NULL, NULL, NULL) < 0) {",
        "struct timeval tv = {0,0};\n\t\tif(select(MAX(xfd, cmdfd)+1, &rfd, NULL, NULL, XPending(xw.dis) ? &tv : NULL) < 0) {")
# Register ICCCM close before mapping; handle it as a hangup, not SIGKILL.
replace("static void (*handler[LASTEvent])(XEvent *) = {",
        "static void dp5_close(XEvent *e);\\nstatic void (*handler[LASTEvent])(XEvent *) = {\\n    [ClientMessage] = dp5_close,")
replace("static pid_t pid;", """static pid_t pid;
static Atom dp5_delete, dp5_protocols;
static void dp5_close(XEvent *e) {
    if(e->xclient.message_type==dp5_protocols &&
       (Atom)e->xclient.data.l[0]==dp5_delete && pid>0)
        kill(pid,SIGHUP);
}
""")
replace("XMapWindow(xw.dis, xw.win);",
        'dp5_delete=XInternAtom(xw.dis,"WM_DELETE_WINDOW",False);\\n'
        '    dp5_protocols=XInternAtom(xw.dis,"WM_PROTOCOLS",False);\\n'
        '    XSetWMProtocols(xw.dis,xw.win,&dp5_delete,1);\\n'
        '    XMapWindow(xw.dis, xw.win);')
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
# Cache the effective displayed cell (including selection and cursor).
# Expose/resizes invalidate the cache; normal PTY input draws changed cells.
a=s.index("void\ndraw(int redraw_all) {")
b=s.index("\n}\n",a)+2
s=s[:a]+'''static Glyph *painted;
static int painted_cols, painted_rows;
static Glyph visible_cell(int x,int y) {
    Glyph g=term.line[y][x];
    if(!(g.state & GLYPH_SET))
        g=(Glyph){' ',ATTR_NULL,DefaultFG,DefaultBG,GLYPH_SET};
    if(sel.bx!=-1 && selected(x,y)) g.mode ^= ATTR_REVERSE;
    if(x==term.c.x && y==term.c.y && !(term.c.state & CURSOR_HIDE) && xw.hasfocus)
        g=(Glyph){g.c,ATTR_NULL,DefaultBG,DefaultCS,GLYPH_SET};
    return g;
}
static int same_cell(Glyph a,Glyph b) {
    return a.c==b.c && a.mode==b.mode && a.fg==b.fg && a.bg==b.bg && a.state==b.state;
}
void
draw(int redraw_all) {
    int x,y,ox,n;
    Glyph g,base;
    char buf[DRAW_BUF_SIZ];
    if(painted_cols!=term.col || painted_rows!=term.row || !painted) {
        free(painted);
        painted=calloc((size_t)term.col*term.row,sizeof(*painted));
        if(!painted) die("DP5 st screen cache allocation failed\\n");
        painted_cols=term.col; painted_rows=term.row;
        redraw_all=1;
    }
    if(redraw_all) {
        XSetForeground(xw.dis,dc.gc,dc.col[DefaultBG]);
        XFillRectangle(xw.dis,xw.win,dc.gc,0,0,xw.w,xw.h);
    }
    for(y=0;y<term.row;y++) {
        n=0; ox=0; base=(Glyph){0};
        for(x=0;x<term.col;x++) {
            Glyph *old=&painted[y*term.col+x];
            int dirty;
            g=visible_cell(x,y);
            dirty=redraw_all || !same_cell(*old,g);
            if(n && (!dirty || ATTRCMP(base,g) || n>=DRAW_BUF_SIZ)) {
                xdraws(buf,base,ox,y,n); n=0;
            }
            if(!dirty) continue;
            *old=g;
            if(!n) {ox=x; base=g;}
            buf[n++]=g.c;
        }
        if(n) xdraws(buf,base,ox,y,n);
    }
    XFlush(xw.dis);
}'''+s[b:]
(p/"st.c").write_text(s)
