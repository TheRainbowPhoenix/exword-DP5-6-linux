#!/usr/bin/env python3
"""Real SH4 st, CATWM and BusyBox vi. Save a file using EX-word keys."""
import json,time,re
from PIL import ImageChops

def wait_damage(qmp, out, name, before, minimum_y=0, timeout=30):
    """Wait for actual LCD damage, without resending a toggle/key."""
    deadline = time.monotonic() + timeout
    damage = None
    while time.monotonic() < deadline:
        after = qmp.shot(out, name)
        damage = ImageChops.difference(before, after).getbbox()
        if damage and damage[1] >= minimum_y:
            return after, damage
        time.sleep(.5)
    raise RuntimeError(f"{name}: no expected LCD damage (last={damage})")


def wait_idle(qmp, out, settle=3.0, timeout=30):
    """Wait for initial paint/cursor, then require a continuous quiet window."""
    # Retain the original initial-paint grace period; subsequent changes
    # reset the quiet interval rather than count as idle.
    time.sleep(3)
    deadline = time.monotonic() + timeout
    base = qmp.shot(out, "x11-settling")
    stable_since = time.monotonic()
    while time.monotonic() < deadline:
        time.sleep(.5)
        image = qmp.shot(out, "x11-settling")
        if ImageChops.difference(base, image).getbbox() is not None:
            base = image
            stable_since = time.monotonic()
        elif time.monotonic() - stable_since >= settle:
            base = qmp.shot(out, "x11-desktop")
            time.sleep(1)
            idle = qmp.shot(out, "x11-idle")
            assert ImageChops.difference(base, idle).getbbox() is None, "LCD changed after settling"
            return base
    raise RuntimeError("X11 display did not settle into a static desktop")


def verify_x11(qmp,out,glyphs,wait_console,ram_mib=8,network_probe=None,sd_swap=False,desktop_dev=False,sntp_test=False):
    # Replacing the interactive ash frees its stack, page tables and heap.
    # PID 1 already respawns the console shell when startx exits.
    command = "exec startx" if ram_mib <= 5 or network_probe is not None else "startx"
    for k in command:qmp.press("f12" if k == " " else k,.22)
    qmp.press("ret",.3)
    # XQueryTree and XGetInputFocus from a real client prove two tiles.
    # Pixel colors alone are not a reliable readiness predicate.
    deadline=time.monotonic()+(180 if ram_mib <= 5 else 120)
    last=None
    supervisor_ready=False
    while time.monotonic()<deadline:
        state=qmp.console(out,glyphs)
        if state!=last:
            print("X11 startup console:\n"+state,flush=True)
            last=state
        supervisor_ready |= "X11 SUPERVISOR READY" in state
        if "X11 START FAILED" in state or "Out of memory" in state:
            qmp.shot(out,"x11-start-failed")
            (out/"x11-start-failed.txt").write_text(state)
            raise RuntimeError("guest reported X11 startup failure:\n"+state)
        if "X11 DESKTOP READY" in state:
            # Boot already validates the applet; record this additional
            # startup marker when the 40-row console has not scrolled it off.
            (out/"x11-supervisor.json").write_text(json.dumps({"startup_marker_seen":supervisor_ready}))
            qmp.shot(out,"x11-desktop")
            break
        time.sleep(1)
    else:
        qmp.shot(out,"x11-start-timeout")
        (out/"x11-start-timeout.txt").write_text(last or "")
        raise RuntimeError("X11 client geometry never became ready")
    # Capture the memory report before interactive edits can change PSS.
    startmem=wait_console(qmp,out,glyphs,lambda t: "DP5 X11 MEMORY END" in t, "x11-memory",60)
    if network_probe is not None:
        network_probe()
        print("DP5 USB IPV4 WHILE X11 ACTIVE PASS",flush=True)
    base=wait_idle(qmp,out)
    # On a 50 MHz guest, file-backed instruction faults can delay input.
    # Require the actual editor repaint before testing the overlay; a
    # keyboard toggle is sent once and must visibly change the panel.
    key_gap = .8 if ram_mib <= 6 else .3
    key_hold = .6 if ram_mib <= 6 else .25
    for k in "icc":qmp.press(k,key_gap,hold=key_hold)
    before,_=wait_damage(qmp,out,"x11-before-keyboard",base)
    qmp.press("f12",.5,hold=key_hold)
    keyboard,damage=wait_damage(qmp,out,"x11-keyboard",before,216)
    qmp.press("right",.5,hold=key_hold)
    moved,move=wait_damage(qmp,out,"x11-selection",keyboard,280)
    qmp.press("left",key_gap,hold=key_hold);qmp.press("ret",key_gap,hold=key_hold)
    qmp.press("f12",key_gap,hold=key_hold)
    for k in "proof":qmp.press(k,key_gap,hold=key_hold)
    qmp.shot(out,"x11-vi-insert")
    qmp.press("f12",key_gap,hold=key_hold)
    qmp.press("left",key_gap,hold=key_hold);qmp.press("left",key_gap,hold=key_hold);qmp.press("ret",key_gap,hold=key_hold) # ESC
    qmp.press("f12",key_gap,hold=key_hold)
    qmp.key("shift",True)
    try:
        qmp.press("z",key_gap,hold=key_hold);qmp.press("z",key_gap,hold=key_hold)
    finally:qmp.key("shift",False)
    time.sleep(3)
    qmp.shot(out,"x11-vi-saved")
    if desktop_dev:
        from exqlem_desktop_dev import verify_desktop_dev
        verify_desktop_dev(qmp,out)
    if sntp_test:
        from exqlem_sntp import verify_sntp_desktop
        verify_sntp_desktop(qmp,out)
    # Baseline keyboard-navigation quit: desktop-dev leaves panel closed
    # and explicitly resets the selection to ESC with a touch beforehand.
    if desktop_dev or sntp_test:
        qmp.press("f12",key_gap,hold=key_hold)
        qmp.touch(495,304)
    else:
        qmp.press("f12",key_gap,hold=key_hold);qmp.press("right",key_gap,hold=key_hold);qmp.press("ret",key_gap,hold=key_hold)
    def complete(text):
        return all(s in text for s in ("CCOMP X11 EXIT OK","CCOMP X11 CATWM GEOMETRY PASS",
                                        "X11 VI FILE PASS","CCOMP X11 SESSION PASS"))
    text=wait_console(qmp,out,glyphs,complete,"x11-console-restored",45)
    mem={}
    for role,rss,hwm,pss in re.findall(r"MEM ([\w-]+) (\d+) (\d+) (\d+)",startmem+"\n"+text):
        mem[role]={"rss_kib":int(rss),"hwm_kib":int(hwm),"pss_kib":int(pss)}
    clients=("wm","st-shell","st-vi","vi")
    budget=all(k in mem and mem[k]["pss_kib"]<=1024 for k in clients)
    totals=dict((k,int(v)) for k,v in re.findall(r"(MemTotal|MemFree|MemAvailable|SwapTotal|SwapFree):\s+(\d+) kB",startmem+"\n"+text))
    assert 0<totals.get("MemTotal",0)<=ram_mib*1024, totals
    swap_device = None
    if sd_swap:
        assert totals.get("SwapTotal")==16380, totals
        assert 0<=totals.get("SwapFree",-1)<=16380, totals
        evidence = re.findall(r"DP5 SWAP DEVICE /dev/dp5sd3 (\d+) (\d+)",startmem+"\n"+text)
        assert evidence, "missing native SD swap evidence"
        size, used = map(int,evidence[-1])
        assert size==16380 and 0<=used<=size, evidence
        swap_device = {"device":"/dev/dp5sd3","total_kib":size,"used_kib":used}
        print("DP5 NATIVE SD SWAP ACTIVE",json.dumps(swap_device),flush=True)
    else:
        assert totals.get("SwapTotal")==0, totals
    expected_root = "RGB332" if ram_mib <= 5 else "RGB565"
    assert f"X11 {expected_root} ROOT PASS" in startmem+"\n"+text
    assert "X11 LATIN1 FONT PASS" in startmem+"\n"+text
    (out/"x11-verified.json").write_text(json.dumps({
        "ram_budget_mib":ram_mib,"system_memory_kib":totals,"sd_swap":swap_device,
        "usb_ipv4_while_x11_active":network_probe is not None,
        "server":"native TinyX","window_manager":"CATWM","terminal":"upstream pre-Xft st",
        "editor":"BusyBox vi","file":"cc proofDP5 vi demo",
        "keyboard_bounds":damage,"selection_bounds":move,"console_restored":True,
        "memory_kib":mem,"client_pss_budget_1mib_pass":budget},indent=2))
    print("DP5 NATIVE X11 CATWM ST VI FILE PASS",flush=True)
    print("DP5 X11 RAM BUDGET",json.dumps(mem),flush=True)
    assert all(k in mem for k in (*clients,"server")), "missing guest PSS evidence"
    assert budget, "one or more X11 client PSS readings exceed 1 MiB"
