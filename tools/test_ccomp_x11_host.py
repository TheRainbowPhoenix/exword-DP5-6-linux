#!/usr/bin/env python3
"""Real embedded TinyX + CATWM + two Xlib clients, no mock X server."""
import json, os, subprocess, sys, time
from pathlib import Path
from PIL import Image, ImageChops

out=Path(sys.argv[1]).resolve()
env=dict(os.environ,DISPLAY=":77",XAUTHORITY="/dev/null")
log=(out/"host-session.log").open("w")
server=subprocess.Popen([str(out/"ccomp-x11"),"--headless","--display","77",
    "--dump",str(out/"live.ppm")],stdin=subprocess.PIPE,stdout=log,stderr=subprocess.STDOUT)
children=[]
def wait_for(check, seconds=25):
    deadline=time.monotonic()+seconds
    while time.monotonic()<deadline:
        if server.poll() is not None: raise RuntimeError("TinyX exited")
        result=check()
        if result:return result
        time.sleep(.15)
    raise RuntimeError("timeout")
def launch(*args):
    p=subprocess.Popen([str(out/args[0]),*args[1:]],env=env,stdout=log,stderr=subprocess.STDOUT)
    children.append(p)
    return p
def snapshot(name):
    with Image.open(out/"live.ppm") as im:
        im=im.convert("RGB")
    im.save(out/name)
    return im
def keys(b):
    server.stdin.write(b);server.stdin.flush();time.sleep(.4)
try:
    wait_for(lambda:Path("/tmp/.X11-unix/X77").is_socket())
    wm=launch("catwm")
    wait_for(lambda:"CATWM READY" in (out/"host-session.log").read_text())
    launch("cterm")
    time.sleep(.6)
    launch("cterm","--info")
    def probe():
        p=subprocess.run([str(out/"xprobe")],env=env,capture_output=True,text=True,timeout=5)
        return p.stdout if p.returncode==0 else None
    proof=wait_for(probe)
    (out/"geometry.txt").write_text(proof)
    time.sleep(.5)
    before=snapshot("x11-desktop.png")
    keys(b"\x1d")
    keyboard=snapshot("x11-keyboard.png")
    bounds=ImageChops.difference(before,keyboard).getbbox()
    assert bounds and bounds[1]>=216,bounds
    keys(b"\x1b[C")
    select=snapshot("x11-selection.png")
    change=ImageChops.difference(keyboard,select).getbbox()
    assert change and change[1]>=280,change
    keys(b"\x1b[D")
    keys(b"\x1d")
    hidden=snapshot("x11-hidden.png")
    assert ImageChops.difference(before,hidden).getbbox() is None
    # Current CATWM focus is the info client. X11 input must change its pixels.
    keys(b"x11proof")
    text=snapshot("x11-input.png")
    diff=ImageChops.difference(hidden,text).getbbox()
    assert diff and diff[0]>=250,diff
    # Exercise the actual on-screen keyboard's QUIT action.
    keys(b"\x1d\x1b[D\r")
    assert server.wait(timeout=10)==0
    (out/"host-verified.json").write_text(json.dumps({
        "server":"TinyX native embedding","wm":"CATWM","geometry":proof,
        "keyboard_bounds":bounds,"selection_bounds":change,"input_bounds":diff},indent=2))
    print("CCOMP REAL X11 HOST CATWM KEYBOARD PASS")
finally:
    if server.poll() is None:
        server.terminate()
        try:server.wait(5)
        except subprocess.TimeoutExpired:server.kill();server.wait()
    for p in children:
        if p.poll() is None:p.terminate()
    for p in children:
        try:p.wait(5)
        except subprocess.TimeoutExpired:p.kill();p.wait()
    log.close()
