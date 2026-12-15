#!/usr/bin/env python3
"""Real QMP pen input through the DP5 I2C converter; no guest text injection."""
import time
from PIL import ImageChops

PAGES = ("1234567890.,/-\\:;?=+!@#$%^&*()",
         "1234567890[]{}<>|'\"\x60_%~!@#$^&*")
C_SOURCE = '#include <stdio.h>\nint flag=1;\nint zero;\nint main(void){if(flag&&!zero)puts("Hello world");return 0;}\n'

class TouchTyper:
    def __init__(self,qmp):
        self.qmp=qmp
        self.open=False
        self.page=0

    def panel(self,on):
        if on!=self.open:
            self.qmp.press("f12",.4,hold=.35)
            self.open=on

    def key(self,i):
        assert self.open and 0<=i<38
        if i<30:
            x=(2*(i%10)+1)*528//20
            y=216+(i//10)*24+12
        else:
            x=(2*(i-30)+1)*528//16
            y=304
        self.qmp.touch(x,y,gap=.3,hold=.35)

    def text(self,text):
        for ch in text:
            if ch.isascii() and ch.isalpha():
                if ch.isupper(): self.qmp.key("shift",True)
                try: self.qmp.press(ch.lower(),.20,hold=.24)
                finally:
                    if ch.isupper(): self.qmp.key("shift",False)
                continue
            self.panel(True)
            controls={" ":30,"\t":31,"\n":33,"\x1b":36}
            if ch in controls:
                self.key(controls[ch])
                continue
            if ch not in PAGES[self.page]:
                self.key(34);self.page^=1
            if ch not in PAGES[self.page]:
                raise ValueError(f"unavailable OSK symbol {ch!r}")
            self.key(PAGES[self.page].index(ch))

    def command(self,text):
        self.text(text+"\n")
        self.panel(False)

def wait_screenshot(qmp,out,name,predicate,timeout):
    deadline=time.monotonic()+timeout
    while True:
        im=qmp.shot(out,name)
        if predicate(im):
            return im
        if time.monotonic()>=deadline:
            raise AssertionError(f"{name}: expected application pixels did not appear")
        time.sleep(.5)


# The desktop-dev profile is RGB565. These are the LCD-expanded colors
# of CATWM's #2bb8a3 focus and #557180 inactive two-pixel borders.
FOCUSED=(41,186,165)
UNFOCUSED=(82,113,132)


def tiles(im):
    """Read actual CATWM rectangular borders, ordered master then stack.
    Don't infer focus from pointer position, or assume a shell is on the left.
    """
    im=im.convert("RGB")
    width,height=im.size
    pixels=im.load()
    pending={(x,y) for y in range(height) for x in range(width)
             if pixels[x,y] in (FOCUSED,UNFOCUSED)}
    boxes=[]
    while pending:
        x,y=pending.pop()
        color=pixels[x,y]
        todo=[(x,y)]
        l=r=x
        t=b=y
        count=0
        while todo:
            x,y=todo.pop()
            count+=1
            l,r,t,b=min(l,x),max(r,x),min(t,y),max(b,y)
            for a,z in ((x-1,y),(x+1,y),(x,y-1),(x,y+1)):
                if (a,z) in pending and pixels[a,z]==color:
                    pending.remove((a,z))
                    todo.append((a,z))
        tw,th=r-l+1,b-t+1
        # Exact rectangle perimeter for a two-pixel border, allowing a
        # little cursor overlap. Reject text or colored demo pixels.
        expected=4*(tw+th)-16
        if tw>=40 and th>=40 and .90*expected<=count<=1.05*expected:
            boxes.append(((l,t,r+1,b+1),color==FOCUSED))
    return sorted(boxes,key=lambda tile:(tile[0][0],tile[0][1]))


def interior(box):
    l,t,r,b=box
    return l+2,t+2,r-2,b-2


def center(box):
    l,t,r,b=box
    return (l+r)//2,(t+b)//2


def tile_at(im,box):
    # Tile bounds are invariant while its app runs, only focus can change.
    return next((focused for b,focused in tiles(im) if b==box),None)


def wait_tiles(qmp,out,name,n,timeout=30):
    im=wait_screenshot(qmp,out,name,lambda im:len(tiles(im))==n,timeout)
    return im,tiles(im)


def focus_tile(qmp,out,name,box):
    qmp.touch(*center(box),gap=.6,hold=.45)
    return wait_screenshot(qmp,out,name,lambda im:tile_at(im,box) is True,15)


def open_terminal(qmp,out,name,count=2):
    # CATWM add_window appends to its linked list; its vertical tiler
    # places the appended client last in the stack. Wait for ALL borders,
    # then touch that actual tile. An F1 repaint alone proves no focus.
    qmp.press("f1",2,hold=.4)
    im,boxes=wait_tiles(qmp,out,name,count+1)
    box=boxes[-1][0]
    focus_tile(qmp,out,name+"-focused",box)
    return box


def close_tile(qmp,out,name,box,count):
    focus_tile(qmp,out,name+"-focused",box)
    qmp.press("f4",2,hold=.4)
    return wait_tiles(qmp,out,name,count)[0]


def launch_menu(qmp,out,name,row,count=2):
    qmp.press("f3",2,hold=.4)
    im,boxes=wait_tiles(qmp,out,name,count+1)
    box=boxes[-1][0]
    l,t,r,b=interior(box)
    # First item is selected/black, lower rows are white. Ensure the
    # menu itself has painted before one real touch selects its row.
    def menu_visible(im):
        crop=im.crop((l,t,r,b)).convert("RGB")
        return sum(min(p)>220 for p in crop.getdata())>crop.width*crop.height//2
    wait_screenshot(qmp,out,name,menu_visible,15)
    qmp.touch((l+r)//2,t+(2*row+1)*(b-t)//8,gap=2,hold=.45)
    return box


def changed_pixels(a,b,box):
    diff=ImageChops.difference(a.crop(interior(box)).convert("RGB"),
                               b.crop(interior(box)).convert("RGB"))
    return sum(p!=(0,0,0) for p in diff.getdata())


def light_window(im,box):
    crop=im.crop(interior(box)).convert("RGB")
    return sum(min(p)>220 for p in crop.getdata())>crop.width*crop.height*.65


def verify_desktop_dev(qmp,out):
    t=TouchTyper(qmp)
    # The baseline vi wrapper has returned to an interactive shell in
    # the right tile. Explicitly switch to the left terminal by touch.
    before=qmp.shot(out,"x11-touch-before-focus")
    qmp.touch(120,80,gap=1,hold=.7)
    focused=qmp.shot(out,"x11-touch-first-focus")
    assert ImageChops.difference(before.crop((0,0,528,216)),
                                focused.crop((0,0,528,216))).getbbox(), "touch did not change X11 focus"
    t.panel(True)
    before=qmp.shot(out,"x11-touch-before-osk")
    t.key(34)
    t.page^=1
    after=qmp.shot(out,"x11-touch-after-page")
    assert ImageChops.difference(before.crop((0,216,528,288)),
                                after.crop((0,216,528,288))).getbbox(), "touch OSK PAGE did not change symbols"
    t.key(34)
    t.page^=1
    t.panel(False)
    t.command("sddata")
    time.sleep(2)
    qmp.touch(420,80)
    t.command("vi /data/hello.c")
    time.sleep(2)
    qmp.shot(out,"x11-touch-editor-focused")
    t.text("i"+C_SOURCE.rstrip("\n"))
    qmp.shot(out,"x11-touch-c-source-osk")
    t.text("\x1b:w\n")
    t.panel(False)
    time.sleep(2)
    # Keep vi open on the saved C file while the other tile compiles.
    qmp.shot(out,"x11-touch-c-saved")
    # Compile/run in the OTHER tile; no shell typing shortcut via QMP.
    qmp.touch(120,80)
    qmp.shot(out,"x11-touch-compiler-focused")
    t.text("cc /data/hello.c -o /tmp/hello")
    qmp.shot(out,"x11-touch-compile-command-osk")
    t.text("\n")
    t.panel(False)
    time.sleep(12)
    qmp.shot(out,"x11-native-sh4cc-compiled")
    t.command("/tmp/hello >/data/hello.txt")
    t.command("cat /data/hello.txt")
    t.command("cat /tmp/hello >/data/hello.elf")
    t.command("sync")
    time.sleep(3)
    qmp.shot(out,"x11-touch-c-run")
    # The original C editor and compiler stay open. Explicitly focus
    # the appended F1 terminal; earlier runs wrote the marker into the
    # OLD shell and accidentally closed it, reordering the two tiles.
    wait_tiles(qmp,out,"x11-before-f1",2)
    terminal=open_terminal(qmp,out,"x11-f1-terminal")
    t.command("echo new >/data/f1.txt")
    t.command("sync")
    close_tile(qmp,out,"x11-f4-closed",terminal,2)

    # Touch the actual F3 menu's second row and verify the replacement
    # client in the SAME tile, not unrelated cursor or border damage.
    box=launch_menu(qmp,out,"x11-launcher",1)
    def line_visible(im):
        if tile_at(im,box) is None:return False
        pixels=list(im.crop(interior(box)).convert("RGB").getdata())
        return (sum(r>180 and g<70 and b<70 for r,g,b in pixels)>25 and
                sum(g>180 and r<70 and b<70 for r,g,b in pixels)>25)
    wait_screenshot(qmp,out,"x11-js-line",line_visible,30)
    close_tile(qmp,out,"x11-js-line-closed",box,2)

    # Select Dino through the launcher, never via a guessed shell tile.
    box=launch_menu(qmp,out,"x11-dino-launcher",2)
    # The menu was white in only three rows; Dino clears the WHOLE
    # client white and removes the black selected first row.
    def dino_visible(im):
        l,t,r,b=interior(box)
        top=im.crop((l,t,r,t+(b-t)//5)).convert("RGB")
        return (tile_at(im,box) is not None and light_window(im,box)
                and sum(min(p)>220 for p in top.getdata())>top.width*top.height*.8)
    dino=wait_screenshot(qmp,out,"x11-js-dino",dino_visible,30)
    # Touch starts the game. Require a real content change, then an
    # autonomous animation frame with NO further pen or keyboard event.
    qmp.touch(*center(box),gap=.15,hold=.35)
    running=wait_screenshot(qmp,out,"x11-js-dino-running",
        lambda im:dino_visible(im) and changed_pixels(dino,im,box)>180,10)
    wait_screenshot(qmp,out,"x11-js-dino-animated",
        lambda im:dino_visible(im) and changed_pixels(running,im,box)>30,8)
    close_tile(qmp,out,"x11-js-dino-closed",box,2)

    # A fresh, explicitly focused F1 shell owns the HTTP command and
    # redirection. The editor must never receive this command. When
    # the browser closes, sync its persisted nonce and exit THAT shell.
    terminal=open_terminal(qmp,out,"x11-web-terminal")
    t.text("mqjs /apps/dp5x11/web.js >/data/web.txt;sync;exit")
    qmp.shot(out,"x11-web-command-osk")
    t.text("\n")
    t.panel(False)
    im,boxes=wait_tiles(qmp,out,"x11-web-window-created",4,45)
    box=boxes[-1][0]
    def web_visible(im):
        if tile_at(im,box) is None or not light_window(im,box):return False
        pixels=list(im.crop(interior(box)).convert("RGB").getdata())
        return sum(b>180 and r<70 and g<70 for r,g,b in pixels)>25
    wait_screenshot(qmp,out,"x11-js-web",web_visible,45)
    focus_tile(qmp,out,"x11-js-web-focused",box)
    qmp.press("f4",2,hold=.4)
    # Browser returns, shell runs sync and exit; both extra windows
    # must disappear before the OSK quit step. No blind terminal taps.
    wait_tiles(qmp,out,"x11-js-web-closed",2,30)
    print("DP5 TOUCH C AND JS SESSION SENT; HOST SD PROOF REQUIRED",flush=True)
