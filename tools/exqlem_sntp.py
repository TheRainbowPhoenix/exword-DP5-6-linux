"""SNTP USB integration and actual LCD recording, using the existing QMP."""
import contextlib
import json
from pathlib import Path
import subprocess
import sys
import time

from exqlem_desktop_dev import TouchTyper, focus_tile, launch_menu, wait_tiles


@contextlib.contextmanager
def host_sntp(prefix, out):
    path = out/"sntp-host.jsonl"
    with path.open("w") as log:
        proc = subprocess.Popen([*prefix, sys.executable, "-u",
            str(Path(__file__).with_name("sntp_gateway.py").resolve()),
            "--test-seed-port", "8123"], stdout=log, stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic()+15
            while '"event": "ready"' not in path.read_text():
                if proc.poll() is not None or time.monotonic() >= deadline:
                    raise RuntimeError("SNTP gateway not ready: "+path.read_text())
                time.sleep(.2)
            yield
            events=[json.loads(line) for line in path.read_text().splitlines()]
            for port in (8123,123):
                assert any(e.get("event")=="reply" and e["port"]==port and
                           e["peer"]=="192.168.77.2" for e in events), events
        finally:
            # Namespace process is root-owned; terminate only this test's
            # process via the existing isolated namespace (no host daemons).
            ns=prefix[-1]
            pids=subprocess.check_output(["sudo","ip","netns","pids",ns],text=True).split()
            for pid in pids:
                subprocess.run(["sudo","kill","-TERM",pid],check=False)
            proc.wait(timeout=10)


def verify_sntp_desktop(qmp,out):
    t=TouchTyper(qmp)
    im,boxes=wait_tiles(qmp,out,"sntp-desktop",2)
    # CATWM focuses on EnterNotify, not a click in a window that already
    # contains the pointer. Move to the other shell first if needed.
    if not boxes[0][1]:
        focus_tile(qmp,out,"sntp-other-shell",boxes[1][0])
    focus_tile(qmp,out,"sntp-shell",boxes[0][0])
    t.command("sddata")
    time.sleep(2)
    # Clock is a separate interpreter process reading the kernel time.
    launch_menu(qmp,out,"sntp-clock-launcher",4,count=2)
    im,boxes=wait_tiles(qmp,out,"sntp-clock",3)
    focus_tile(qmp,out,"sntp-command-focus",boxes[0][0])
    t.text("sh /apps/dp5x11/sntptest.sh")
    qmp.shot(out,"sntp-command")
    frames=out/"sntp-frames"
    frames.mkdir(exist_ok=True)
    start=time.monotonic()
    stamps=[]
    for i in range(5):
        qmp.shot(frames,f"frame-{i:03d}")
        stamps.append(time.monotonic()-start)
        time.sleep(.2)
    t.text("\n")
    t.panel(False)
    resumed=time.monotonic()
    for i in range(5,90):
        qmp.shot(frames,f"frame-{i:03d}")
        stamps.append(time.monotonic()-start)
        time.sleep(max(0,resumed+(i-4)*.2-time.monotonic()))
    (out/"sntp-frame-times.json").write_text(json.dumps(stamps))
    qmp.shot(out,"sntp-after")
    # Final persisted time evidence is checked outside the emulator.
    print("DP5 SNTP LCD CAPTURE COMPLETE",flush=True)
