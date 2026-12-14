#!/usr/bin/env python3
"""Real SH4 st, CATWM and BusyBox vi. Save a file using EX-word keys."""
import json,time,re
from PIL import ImageChops

def verify_x11(qmp,out,glyphs,wait_console):
    for k in "startx":qmp.press(k,.22)
    qmp.press("ret",.3)
    deadline=time.monotonic()+90
    while time.monotonic()<deadline:
        base=qmp.shot(out,"x11-desktop")
        # Actual CATWM focus and unfocus border pixels, not custom UI colors.
        a=base.getpixel((4,4));b=base.getpixel((318,4))
        if max(abs(x-y) for x,y in zip(a,(82,113,132)))<15 and max(abs(x-y) for x,y in zip(b,(41,186,165)))<15:
            break
        time.sleep(.5)
    else:raise RuntimeError("two native st tiles not visible")
    time.sleep(3)
    base=qmp.shot(out,"x11-desktop")
    time.sleep(.5)
    idle=qmp.shot(out,"x11-idle")
    assert ImageChops.difference(base,idle).getbbox() is None
    for k in "icc":qmp.press(k,.3)
    time.sleep(1)
    before=qmp.shot(out,"x11-before-keyboard")
    qmp.press("f12",.5)
    keyboard=qmp.shot(out,"x11-keyboard")
    damage=ImageChops.difference(before,keyboard).getbbox()
    assert damage and damage[1]>=216,damage
    qmp.press("right",.5)
    moved=qmp.shot(out,"x11-selection")
    move=ImageChops.difference(keyboard,moved).getbbox()
    assert move and move[1]>=280,move
    qmp.press("left",.3);qmp.press("ret",.5)
    qmp.press("f12",.5)
    for k in "proof":qmp.press(k,.3)
    qmp.shot(out,"x11-vi-insert")
    qmp.press("f12",.4)
    qmp.press("left",.3);qmp.press("left",.3);qmp.press("ret",.4) # ESC
    qmp.press("f12",.5)
    qmp.key("shift",True)
    try:
        qmp.press("z",.3);qmp.press("z",.5)
    finally:qmp.key("shift",False)
    time.sleep(2)
    qmp.shot(out,"x11-vi-saved")
    qmp.press("f12",.4);qmp.press("right",.4);qmp.press("ret",.4)
    def complete(text):
        return all(s in text for s in ("CCOMP X11 EXIT OK","CCOMP X11 CATWM GEOMETRY PASS",
                                        "X11 VI FILE PASS","CCOMP X11 SESSION PASS"))
    text=wait_console(qmp,out,glyphs,complete,"x11-console-restored",45)
    mem={}
    for role,rss,hwm,pss in re.findall(r"MEM ([\w-]+) (\d+) (\d+) (\d+)",text):
        mem[role]={"rss_kib":int(rss),"hwm_kib":int(hwm),"pss_kib":int(pss)}
    clients=("wm","st-shell","st-vi","vi")
    budget=all(k in mem and mem[k]["pss_kib"]<=1024 for k in clients)
    (out/"x11-verified.json").write_text(json.dumps({
        "server":"native TinyX","window_manager":"CATWM","terminal":"upstream pre-Xft st",
        "editor":"BusyBox vi","file":"cc proofDP5 vi demo",
        "keyboard_bounds":damage,"selection_bounds":move,"console_restored":True,
        "memory_kib":mem,"client_pss_budget_1mib_pass":budget},indent=2))
    print("DP5 NATIVE X11 CATWM ST VI FILE PASS",flush=True)
    print("DP5 X11 RAM BUDGET",json.dumps(mem),flush=True)
    assert all(k in mem for k in (*clients,"server")), "missing guest PSS evidence"
    assert budget, "one or more X11 client PSS readings exceed 1 MiB"
