#!/usr/bin/env python3
"""Exercise actual partial R61523 windows, physical key input and restoration."""
import json
import time
from pathlib import Path
from PIL import Image, ImageChops

REFERENCE = Path(__file__).resolve().parents[1] / "build/linux/ccomp-dp5/host"


def rgb565(im):
    # The host PPM floors RGB expansion; ExQlem repeats high bits.
    # Compare native 565 channels rather than irrelevant 8-bit rounding.
    return im.point([i & 248 for i in range(256)] +
                    [i & 252 for i in range(256)] +
                    [i & 248 for i in range(256)])


def compare_reference(actual, name):
    path = REFERENCE / (name + ".ppm")
    if not path.is_file():
        return  # local use with a prebuilt kernel
    with Image.open(path) as expected:
        diff = ImageChops.difference(rgb565(actual), rgb565(expected.convert("RGB")))
    assert diff.getbbox() is None, (name, diff.getbbox())


def terminal_text(im, glyphs):
    reverse = {bits: char for char, bits in glyphs.items()}
    lines = []
    for y in range(40,320,8):
        line = []
        for x in range(8,8+46*8,8):
            bits = []
            for dy in range(8):
                row = 0
                for dx in range(8):
                    row = (row << 1) | (min(im.getpixel((x+dx,y+dy))) >= 248)
                bits.append(row)
            line.append(reverse.get(tuple(bits), "?"))
        lines.append("".join(line).rstrip())
    return "\n".join(lines)


def wait_screen(qmp,out,name,glyphs,predicate,timeout=20):
    deadline=time.monotonic()+timeout
    while time.monotonic()<deadline:
        im=qmp.shot(out,name)
        if predicate(terminal_text(im,glyphs)):
            return im
        time.sleep(.25)
    raise RuntimeError(f"{name}: terminal did not show expected output: {terminal_text(im,glyphs)!r}")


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
    compare_reference(idle,"desktop")
    qmp.press("f12",.3)
    keyboard=qmp.shot(out,"ccomp-keyboard")
    damage=ImageChops.difference(base,keyboard).getbbox()
    assert damage and damage[1]>=216 and damage[3]<=320, damage
    compare_reference(keyboard,"keyboard")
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
    compare_reference(hidden,"restored")
    qmp.press("esc",.3)
    metrics="CCOMP EXIT OK windows=71 pixels=284160"
    wait_console(qmp,out,glyphs,lambda s:metrics in s,"ccomp-console-restored",30)
    # Now verify actual PTY input, not just the demo model.
    for key in "ccomp":
        qmp.press(key,.22)
    qmp.press("ret",.3)
    wait_screen(qmp,out,"ccomp-terminal",glyphs,lambda s:any(
        line.strip().startswith("#") for line in s.splitlines()))
    for key in "echo":
        qmp.press(key,.22)
    qmp.press("f12",.3)
    qmp.press("ret",.3)  # SPACE from the on-screen keyboard
    qmp.press("f12",.3)
    for key in "ccproof":
        qmp.press(key,.22)
    qmp.press("ret",.3)
    im=wait_screen(qmp,out,"ccomp-terminal-proof",glyphs,lambda s:
        "echo ccproof" in s and "ccproof" in [l.strip() for l in s.splitlines()])
    (out/"ccomp-terminal-proof.txt").write_text(terminal_text(im,glyphs))
    for key in "exit":
        qmp.press(key,.22)
    qmp.press("ret",.3)
    wait_console(qmp,out,glyphs,lambda s:s.count("CCOMP EXIT OK")>=2,
                 "ccomp-pty-restored",30)
    (out/"ccomp-verified.json").write_text(json.dumps({
        "lcd":"actual R61523 window writes","keyboard_damage":damage,
        "selection_damage":move,"space_inserted":True,
        "idle_pixels_unchanged":True,"console_restored":True,
        "demo_windows":71,"demo_pixels":284160,
        "pty_command":"echo ccproof","pty_output":"ccproof"},indent=2))
    print("DP5 CCOMP AZUR FRAGMENTS LCD KEYBOARD PASS",flush=True)
