#!/usr/bin/env python3
"""Real upstream st + BusyBox vi + CATWM; no mock terminal or X server."""
import json, os, subprocess, sys, time, shlex
from pathlib import Path
from PIL import Image, ImageChops

out=Path(sys.argv[1]).resolve()
env=dict(os.environ,DISPLAY=":77",XAUTHORITY="/dev/null",SHELL="/bin/sh",TERM="vt100",
         PATH=str(out)+os.pathsep+os.environ.get("PATH",""))
inline=out/"inline-geometry.txt"
if os.environ.get("CCOMP_X11_RGB332") == "1":
    inline.unlink(missing_ok=True)
    env.update(DP5_X11_INLINE_PROBE="1",DP5_X11_PROBE_FILE=str(inline))
log=(out/"host-session.log").open("w")
server=subprocess.Popen([str(out/"ccomp-x11"),"--headless","--display","77",
    "--dump",str(out/"live.ppm")],stdin=subprocess.PIPE,stdout=log,stderr=subprocess.STDOUT)
children=[]
def wait_for(check, seconds=25):
    deadline=time.monotonic()+seconds
    while time.monotonic()<deadline:
        if server.poll() is not None:
            raise RuntimeError(f"TinyX exited ({server.returncode}): "+(out/"host-session.log").read_text()[-4000:])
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
    server.stdin.write(b);server.stdin.flush();time.sleep(.45)
def mem(pid):
    fields={}
    for file in ("status","smaps_rollup"):
        try:
            for l in Path(f"/proc/{pid}/{file}").read_text().splitlines():
                if l.startswith(("VmRSS:","VmHWM:","Pss:")):
                    k,v,*_=l.split();fields[k[:-1]]=int(v)
        except FileNotFoundError:pass
    return fields
try:
    wait_for(lambda:Path("/tmp/.X11-unix/X77").is_socket())
    wm=launch("catwm")
    wait_for(lambda:"CATWM READY" in (out/"host-session.log").read_text())
    terminal=launch("st","-t","DP5 terminal")
    time.sleep(.6)
    target=out/"vi-proof.txt"
    target.write_text("DP5 vi demo\n")
    helper=out/"vi-host"
    helper.write_text("#!/bin/sh\nbusybox vi "+shlex.quote(str(target))+"\nexec /bin/sh -i\n")
    helper.chmod(0o755)
    editor=launch("st","-t","DP5 vi","-e",str(helper))
    def probe():
        p=subprocess.run([str(out/"xprobe")],env=env,capture_output=True,text=True,timeout=5)
        return p.stdout if p.returncode==0 else None
    proof=wait_for(probe)
    expected_root = "RGB332" if os.environ.get("CCOMP_X11_RGB332") == "1" else "RGB565"
    assert f"X11 {expected_root} ROOT PASS" in proof, proof
    (out/"geometry.txt").write_text(proof)
    if os.environ.get("CCOMP_X11_RGB332") == "1":
        same=wait_for(lambda:inline.read_text() if inline.exists() else None)
        assert set(same.splitlines()) == set(proof.splitlines()), (same,proof)
        print("CCOMP RGB332 INLINE AND INDEPENDENT GEOMETRY PASS",flush=True)
    time.sleep(1)
    memory={name:mem(p.pid) for name,p in (("wm",wm),("st",terminal),("st-vi",editor),("server",server))}
    before=snapshot("x11-desktop.png")
    keys(b"icc")
    before=snapshot("x11-before-keyboard.png")
    keys(b"\x1d")
    keyboard=snapshot("x11-keyboard.png")
    bounds=ImageChops.difference(before,keyboard).getbbox()
    assert bounds and bounds[1]>=216,bounds
    keys(b"\x1b[C")
    select=snapshot("x11-selection.png")
    change=ImageChops.difference(keyboard,select).getbbox()
    assert change and change[1]>=280,change
    keys(b"\x1b[D\r")  # SPACE
    keys(b"\x1dproof")
    snapshot("x11-vi-insert.png")
    keys(b"\x1d\x1b[D\x1b[D\r")  # ESC (wrap left twice)
    keys(b"\x1dZZ")              # normal-mode save/exit
    wait_for(lambda:target.read_text()=="cc proofDP5 vi demo\n")
    snapshot("x11-vi-saved.png")
    # Exercise F3 -> launcher -> replacement terminal -> F4. The WM
    # must survive the old window's asynchronous DestroyNotify.
    before=snapshot("x11-before-launcher.png")
    keys(b"\x1bOR")
    wait_for(lambda:ImageChops.difference(before,snapshot("x11-host-launcher.png")).getbbox())
    keys(b"\r")
    time.sleep(1)
    assert wm.poll() is None, "CATWM died during launcher replacement"
    snapshot("x11-host-launched-terminal.png")
    keys(b"\x1bOS")
    wait_for(probe)
    assert wm.poll() is None, "CATWM died during window closure"
    snapshot("x11-host-launcher-closed.png")
    print("CCOMP CATWM LAUNCHER REPLACEMENT AND F4 PASS",flush=True)
    keys(b"\x1d\x1b[C\r")       # QUIT
    assert server.wait(timeout=10)==0
    (out/"host-verified.json").write_text(json.dumps({
        "server":"TinyX native embedding","wm":"CATWM","terminal":"upstream st pre-Xft",
        "editor":"BusyBox vi","geometry":proof,"keyboard_bounds":bounds,
        "selection_bounds":change,"file":target.read_text(),"host_memory_kib":memory},indent=2))
    print("CCOMP REAL X11 HOST ST VI FILE PASS")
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
