#!/usr/bin/env python3
"""Exercise actual partial R61523 windows, physical key input and restoration."""
import json
import time
from PIL import ImageChops

def verify_ccomp(qmp,out,glyphs,wait_console):
    for key in "ccompdemo":
        qmp.press(key,.22)
    qmp.press("ret",.3)
    deadline=time.monotonic()+30
    while True:
        base=qmp.shot(out,"ccomp-desktop")
        if base.size==(528,320):
            r,g,b=base.getpixel((4,4))
            # Header RGB565 0x2b8c -> (41,113,99), within expansion rounding.
            if 35<=r<=50 and 100<=g<=125 and 90<=b<=110:
                if base.getpixel((520,312)) != (0,0,0):
                    break
        if time.monotonic()>=deadline:
            raise RuntimeError("ccomp desktop not visible")
        time.sleep(.5)
    time.sleep(.5)
    idle=qmp.shot(out,"ccomp-idle")
    assert ImageChops.difference(base,idle).getbbox() is None
    qmp.press("f12",.3)
    keyboard=qmp.shot(out,"ccomp-keyboard")
    damage=ImageChops.difference(base,keyboard).getbbox()
    assert damage and damage[1]>=216 and damage[3]<=320, damage
    qmp.press("right",.3)
    moved=qmp.shot(out,"ccomp-selection")
    move=ImageChops.difference(keyboard,moved).getbbox()
    assert move and move[1]>=280 and move[3]<=320 and move[2]-move[0]<=176, move
    qmp.press("left",.3)
    qmp.press("ret",.3)
    space=qmp.shot(out,"ccomp-space")
    assert ImageChops.difference(keyboard.crop((0,0,528,216)),
                                 space.crop((0,0,528,216))).getbbox() is not None
    qmp.press("f12",.3)
    hidden=qmp.shot(out,"ccomp-hidden")
    assert ImageChops.difference(base.crop((0,216,528,320)),
                                 hidden.crop((0,216,528,320))).getbbox() is None
    qmp.press("esc",.3)
    wait_console(qmp,out,glyphs,lambda s:"CCOMP EXIT OK" in s,"ccomp-console-restored",30)
    (out/"ccomp-verified.json").write_text(json.dumps({
        "lcd":"actual R61523 window writes","keyboard_damage":damage,
        "selection_damage":move,"space_inserted":True,
        "idle_pixels_unchanged":True,"console_restored":True},indent=2))
    print("DP5 CCOMP AZUR FRAGMENTS LCD KEYBOARD PASS",flush=True)
