#!/usr/bin/env python3
"""Actual guest X11 server, CATWM, two Xlib clients, OSK and tty recovery."""
import json,time
from PIL import ImageChops

def verify_x11(qmp,out,glyphs,wait_console):
    for k in "startx":qmp.press(k,.22)
    qmp.press("ret",.3)
    deadline=time.monotonic()+70
    while time.monotonic()<deadline:
        base=qmp.shot(out,"x11-desktop")
        # A real terminal and info client, different opaque backgrounds.
        # Allow RGB565 expansion rounding; verify both interiors.
        a=base.getpixel((20,200));b=base.getpixel((400,200))
        if max(abs(x-y) for x,y in zip(a,(16,32,41)))<12 and max(abs(x-y) for x,y in zip(b,(33,61,74)))<12:
            break
        time.sleep(.5)
    else:raise RuntimeError("two native X11 tiles not visible")
    time.sleep(1)
    base=qmp.shot(out,"x11-desktop")
    time.sleep(.5)
    idle=qmp.shot(out,"x11-idle")
    assert ImageChops.difference(base,idle).getbbox() is None
    qmp.press("c",.2);qmp.press("c",.2)
    before=qmp.shot(out,"x11-before-keyboard")
    qmp.press("f12",.3)
    keyboard=qmp.shot(out,"x11-keyboard")
    damage=ImageChops.difference(before,keyboard).getbbox()
    assert damage and damage[1]>=216,damage
    qmp.press("right",.3)
    moved=qmp.shot(out,"x11-selection")
    move=ImageChops.difference(keyboard,moved).getbbox()
    assert move and move[1]>=280,move
    qmp.press("left",.3)
    qmp.press("ret",.3)  # on-screen SPACE, delivered to focused X11 client
    qmp.press("f12",.3)
    for k in "proof":qmp.press(k,.22)
    qmp.shot(out,"x11-input")
    qmp.press("f12",.3)
    qmp.press("left",.3)
    qmp.press("ret",.3) # QUIT
    def complete(text):
        return all(s in text for s in ("CCOMP X11 EXIT OK","CCOMP X11 CATWM GEOMETRY PASS",
                                        "X11 INPUT PROOF cc proof","CCOMP X11 SESSION PASS"))
    wait_console(qmp,out,glyphs,complete,"x11-console-restored",45)
    (out/"x11-verified.json").write_text(json.dumps({
        "server":"native TinyX","window_manager":"CATWM",
        "two_independent_xlib_clients":True,"keyboard_bounds":damage,
        "selection_bounds":move,"input":"cc proof","console_restored":True},indent=2))
    print("DP5 NATIVE X11 CATWM CCOMP AZUR PASS",flush=True)
