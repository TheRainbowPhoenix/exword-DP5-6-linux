#!/usr/bin/env python3
"""Boot the installed DP5LP through stock Library, then exercise Linux's tty."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import socket
import subprocess
import struct
import tempfile
import time
from PIL import Image
from exqlem_package import install

ROOT = Path(__file__).resolve().parents[1]
FONT = ROOT / "linux/overlay/arch/sh/boards/mach-dp5/font8x8.h"
LIBRARY = "f9c5f0be2d3c42d1504a5d403819f4a9d24c222ec00d7471d2b639dc0d682b81"
FAVORITES = "0ca621e942a3f197fd63a647a81eb260f40276a52a4c10c50ce8ffca344d5314"
LOADING = {
    "74cf6379aa6e975ed6bc879e3168d141ea8b86861b85ef508e90caef13fc28e2",
    "c577e328bb5a8c83df17f3bccb0fd66a79b6650a899524c26e5e6702ad3d1c47",
}
WIDTH, HEIGHT = 528, 320
VRAM = 0x0C200000
MARKER = "EXQLEM USERSPACE OK"
MACHINE = "EXQLEM MACHINE sh4a_nofpueb"
COMMAND = "echo exqlem"
COMPILER_MARKER = "SH4CC NATIVE COMPILE LINK RUN OK"
HELLO_OUTPUT = "Hello from sh4cc 42"
C_EXAMPLES = ("C arrays 12345 fib=55", "C file linux bytes=5",
              "C args exword 42 hex=2a", "SH4CC C EXAMPLES PASS")
JAVA_OUTPUT = "Hello from SH4JC 42"
JAVA_MARKER = "SH4JC JVM NATIVE PASS"


def java_completed(text):
    lines = [line.strip() for line in text.splitlines()]
    return (JAVA_OUTPUT in lines and JAVA_MARKER in lines and
            "SH4JC JVM NATIVE CHECK FAILED" not in text)


def userspace_ready(text):
    lines = [line.strip() for line in text.splitlines()]
    # A printk can arrive after the prompt and occupy the same row.
    # Require both real init checks plus the prompt, not just a kernel log.
    return (MARKER in lines and MACHINE in lines and
            any(re.match(r"^#(?:\s|$)", line) for line in lines) and
            "EXQLEM USERSPACE CHECK FAILED" not in text and
            "[: not found" not in text)


def compiler_completed(text):
    lines = [line.strip() for line in text.splitlines()]
    return (COMPILER_MARKER in lines and HELLO_OUTPUT in lines and
            all(expected in lines for expected in C_EXAMPLES) and
            "SH4CC NATIVE CHECK FAILED" not in text)


def shell_command_completed(text):
    lines = [line.strip() for line in text.splitlines()]
    return any(line == "exqlem" for line in lines) and any(
        COMMAND in line for line in lines)


def digest(im, bounds):
    return hashlib.sha256(im.crop(bounds).tobytes()).hexdigest()


def screen_state(im):
    if im.size != (WIDTH, HEIGHT):
        return "unknown"
    if digest(im, (130, 145, 400, 175)) in LOADING:
        return "loading"
    title = digest(im, (0, 0, 180, 18))
    if title == FAVORITES:
        return "favorites"
    if title != LIBRARY:
        return "unknown"
    def border(y):
        return sum(max(im.getpixel((x, y))) < 50 for x in range(80, 448)) > 300
    if (any(border(y) for y in range(72, 81)) and
            any(border(y) for y in range(239, 248))):
        return "guidance"
    for x in range(WIDTH):
        if sum(g > r + 45 and g > b + 10 for r, g, b in
               (im.getpixel((x, y)) for y in range(19, 54))) > 5:
            return f"tab-{min(7, round(x / 58))}"
    return "unknown"


def font_map(path=FONT):
    glyphs = {}
    for char, body in re.findall(r"/\*\s*0x([0-9a-fA-F]{2})\s*\*/\s*\{([^}]+)\}",
                                 path.read_text()):
        bits = tuple(int(v, 16) for v in re.findall(r"0x[0-9a-fA-F]{2}", body))
        assert len(bits) == 8
        glyphs[chr(int(char, 16))] = bits
    assert len(glyphs) == 95, "unexpected kernel font format"
    return glyphs


def decode_vram(raw, glyphs):
    """Decode only exact 8x8 console glyphs from actual RGB565 guest RAM."""
    if len(raw) != WIDTH * HEIGHT * 2:
        raise ValueError("truncated VRAM dump")
    reverse = {bits: char for char, bits in glyphs.items()}
    lines = []
    for y in range(0, HEIGHT, 8):
        line = []
        for x in range(0, WIDTH, 8):
            bits = []
            valid = True
            for dy in range(8):
                row = 0
                offset = ((y + dy) * WIDTH + x) * 2
                for dx in range(8):
                    pixel = raw[offset + dx*2:offset + dx*2+2]
                    if pixel not in (b"\0\0", b"\xff\xff"):
                        valid = False
                    row = (row << 1) | (pixel == b"\xff\xff")
                bits.append(row)
            line.append(reverse.get(tuple(bits), "?") if valid else "?")
        lines.append("".join(line).rstrip())
    return "\n".join(lines)


TEXT_HEADER = b"DP5TEXT1"
TEXT_BYTES = len(TEXT_HEADER) + (WIDTH // 8) * (HEIGHT // 8)


def decode_text_cells(raw):
    """Read the real guest console's versioned ASCII cell buffer."""
    if len(raw) != TEXT_BYTES:
        raise ValueError("truncated console cell dump")
    if not raw.startswith(TEXT_HEADER):
        return ""  # Linux has not initialised the compact console yet.
    cells = raw[len(TEXT_HEADER):]
    cols = WIDTH // 8
    return "\n".join(
        "".join(chr(c) if 32 <= c <= 126 else "?" for c in cells[i:i+cols]).rstrip()
        for i in range(0, len(cells), cols))


class QMP:
    def __init__(self, path, proc):
        deadline = time.monotonic() + 30
        while True:
            if proc.poll() is not None:
                raise RuntimeError(f"QEMU exited {proc.returncode}")
            self.sock = socket.socket(socket.AF_UNIX)
            try:
                self.sock.connect(str(path))
                break
            except OSError:
                self.sock.close()
                if time.monotonic() >= deadline:
                    raise
                time.sleep(.2)
        self.sock.settimeout(30)
        self.vram = VRAM
        self.compact_console = False
        self.stream = self.sock.makefile("rw")
        self.stream.readline()
        self.command("qmp_capabilities")

    def command(self, name, **args):
        self.stream.write(json.dumps({"execute": name, "arguments": args}) + "\n")
        self.stream.flush()
        while True:
            line = self.stream.readline()
            if not line:
                raise EOFError("QMP closed")
            response = json.loads(line)
            if "error" in response:
                raise RuntimeError(response)
            if "return" in response:
                return response["return"]

    def hmp(self, command):
        return self.command("human-monitor-command", **{"command-line": command})

    def key(self, key, down):
        self.command("input-send-event", events=[{"type": "key", "data": {
            "down": down, "key": {"type": "qcode", "data": key}}}])

    def press(self, key, gap=2, hold=.25):
        self.key(key, True)
        time.sleep(hold)
        self.key(key, False)
        time.sleep(gap)

    def touch(self, x, y, gap=.65, hold=.45):
        if not (0 <= x < WIDTH and 0 <= y < HEIGHT):
            raise ValueError("touch outside LCD")
        events=[{"type":"abs","data":{"axis":"x","value":(2*x+1)*32768//(2*WIDTH)}},
                {"type":"abs","data":{"axis":"y","value":(2*y+1)*32768//(2*HEIGHT)}},
                {"type":"btn","data":{"button":"left","down":True}}]
        self.command("input-send-event",events=events)
        time.sleep(hold)
        self.command("input-send-event",events=[{"type":"btn","data":{"button":"left","down":False}}])
        time.sleep(gap)

    def shot(self, out, name):
        ppm = out / (name + ".ppm")
        self.command("screendump", filename=str(ppm))
        with Image.open(ppm) as source:
            im = source.convert("RGB")
        im.save(out / (name + ".png"))
        ppm.unlink()
        return im

    def console(self, out, glyphs):
        if self.compact_console:
            raw = self.read_phys(out, self.vram, TEXT_BYTES, "console-cells.bin")
            text = decode_text_cells(raw)
        else:
            raw = self.read_phys(out, self.vram, WIDTH*HEIGHT*2, "vram.bin")
            text = decode_vram(raw, glyphs)
        (out / "console.txt").write_text(text)
        return text

    def read_phys(self, out, address, length, name):
        target = out / name
        target.unlink(missing_ok=True)
        self.hmp(f'pmemsave 0x{address:x} 0x{length:x} "{target}"')
        data = target.read_bytes()
        if len(data) != length:
            raise RuntimeError("incomplete physical memory dump")
        return data

    def close(self):
        self.stream.close()
        self.sock.close()


def enter_library(qmp, out):
    """Same first-boot wizard as ExQlem's native stock USB test."""
    time.sleep(50)
    qmp.shot(out, "boot")
    for i, gap in enumerate((4, 5)):
        qmp.press("ret", gap)
        qmp.shot(out, f"setup-{i}")
    deadline = time.monotonic() + 240
    for i in range(120):
        im = qmp.shot(out, f"startup-{i}")
        state = screen_state(im)
        if state not in ("loading", "unknown"):
            break
        if state == "unknown" and sum(
                count for count, color in im.getcolors(im.width * im.height)
                if max(color) - min(color) > 15) > 300:
            break
        if time.monotonic() >= deadline:
            raise RuntimeError("firmware startup timeout")
        time.sleep(2)
    else:
        raise RuntimeError("firmware startup timeout")

    deadline = time.monotonic() + 240
    last_key = 0
    state_before = None
    i = 0
    while time.monotonic() < deadline:
        im = qmp.shot(out, f"library-{i}")
        i += 1
        state = screen_state(im)
        if state != state_before:
            print("Library state:", state, flush=True)
            state_before = state
            last_key = 0
        if state == "tab-0":
            time.sleep(2)
            if screen_state(qmp.shot(out, "library-ready")) == "tab-0":
                return
        elif state != "loading" and time.monotonic() - last_key >= 6:
            key = ("ret" if state == "guidance" else
                   "left" if state.startswith("tab-") else "f8")
            print("Library key:", key, flush=True)
            last_key = time.monotonic()
            qmp.press(key)
        time.sleep(2)
    raise RuntimeError("internal Library not reached")


def wait_console(qmp, out, glyphs, predicate, name, timeout):
    deadline = time.monotonic() + timeout
    i = 0
    last = None
    history = out / (name+"-history.txt")
    history.write_text("")
    while time.monotonic() < deadline:
        text = qmp.console(out, glyphs)
        if text != last:
            print(f"{name} console:\n{text}", flush=True)
            with history.open("a") as log:
                log.write(text+"\n---\n")
            last = text
        if name == "linux-sd-persistence" and "DP5 SD PERSISTENCE FAILED" in text:
            qmp.shot(out, "linux-sd-failed")
            (out / "linux-sd-failed.txt").write_text(text)
            raise RuntimeError("guest SD persistence check failed:\n" + text)
        if "Kernel panic - not syncing" in text or "Out of memory and no killable processes" in text:
            qmp.shot(out, "linux-kernel-panic")
            (out / "linux-kernel-panic.txt").write_text(text)
            raise RuntimeError("guest kernel panic:\n" + text)
        if name == "linux-userspace" and ("EXQLEM USERSPACE CHECK FAILED" in text or
                                          "DP5 STORAGE INIT FAILED" in text or
                                          "[: not found" in text):
            qmp.shot(out, "linux-init-failed")
            (out / "linux-init-failed.txt").write_text(text)
            raise RuntimeError("Linux reached /init but userspace self-check failed")
        if predicate(text):
            qmp.shot(out, name)
            (out / (name + ".txt")).write_text(text)
            return text
        if i % 5 == 0:
            qmp.shot(out, f"{name}-poll-{i}")
        i += 1
        time.sleep(3)
    raise RuntimeError(f"{name} not reached within {timeout}s")


def verify_handoff(qmp, out, package):
    """Diagnostic payload only: prove firmware load and actual MMU-off entry."""
    deadline = time.monotonic() + 180
    i = 0
    while time.monotonic() < deadline:
        values = struct.unpack(">IIII", qmp.read_phys(
            out, 0x0c9fe000, 16, "handoff.bin"))
        if values[0] == 0x44503548:
            _, sr, mmucr, ccr = values
            assert sr & 0x500000f0 == 0x500000f0, hex(sr)
            assert not mmucr & 1, hex(mmucr)
            expected = (package / "dp5kern.bin").read_bytes()
            actual = qmp.read_phys(out, 0x0c800000, len(expected), "loaded-payload.bin")
            assert actual == expected, "loader did not copy the full payload"
            qmp.shot(out, "handoff")
            result = {"test": "loader diagnostic, NOT Linux",
                      "sr": hex(sr), "mmucr": hex(mmucr), "ccr": hex(ccr),
                      "payload_sha256": hashlib.sha256(actual).hexdigest()}
            (out / "handoff-verified.json").write_text(json.dumps(result, indent=2))
            print("DP5 ADDIN MMU-OFF HANDOFF PASS", result, flush=True)
            return
        if i % 5 == 0:
            qmp.shot(out, f"handoff-poll-{i}")
        time.sleep(2)
        i += 1
    raise RuntimeError("loader handoff diagnostic did not execute")


def docker_command(image, name, root, work, out, env, command):
    """Run QEMU in the pulled image while preserving host paths and USB/IP."""
    cmd = ["docker", "run", "--rm", "--pull", "never", "--name", name,
           "--network", "host", "--user", f"{os.getuid()}:{os.getgid()}",
           "--workdir", str(root)]
    for path in dict.fromkeys((root, work, out)):
        cmd += ["--mount", f"type=bind,source={path},target={path}"]
    for key in sorted(env):
        if key.startswith(("EXW_", "SPU_")):
            cmd += ["--env", key]
    return cmd + [image] + command



def boot(args):
    qemu = Path("/usr/bin/qemu-system-sh4eb") if args.image else args.qemu.resolve()
    plugin = Path("/usr/bin/spu_plugin.so") if args.image else args.plugin.resolve()
    root = args.fixture.resolve()
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    glyphs = font_map()
    with tempfile.TemporaryDirectory(prefix="dp5-exqlem-") as tmp:
        work = Path(tmp)
        overlay = work / "overlay"
        report = install(root / "store/DRV0", overlay / "DRV0", args.package.resolve())
        (out / "install.json").write_text(json.dumps(report, indent=2))
        nand = work / "nand.img"
        # ExQlem's stock E2E uses a fresh erased NAND image (not sparse zeros).
        with nand.open("wb") as stream:
            block = b"\xff" * (4 << 20)
            remaining = 4247552 * 528
            while remaining:
                n = min(len(block), remaining)
                stream.write(block[:n])
                remaining -= n
        machine = (f"exword,rom=rom/ROM32A.BIN,fsmirror=store,"
                   f"fsmirror-overlay={overlay},nand={nand},nand-class=6,"
                   "nand-spb=1024,nand-id=0x98d7000200,"
                   "fsi-audiodev=fsi,fsi-sample-rate=16000")
        env = dict(os.environ, EXW_FSM_TRACE="1", SPU_FSI_NATIVE="1", SPU_FSI_CHANNELS="2",
                   SPU_FSI_RATE="16000", SPU_FSI_CLOCK_HZ="117964800",
                   SPU_FSI_IRQ_VECTOR="1", SPU_MAILBOX_IRQ="1", SPU_START_MODE="vector")
        cmd = [str(qemu), "-machine", machine, "-display", "none", "-serial", "null",
               "-qmp", f"unix:{work / 'qmp.sock'},server=on,wait=off",
               "-icount", "shift=4,align=off,sleep=on", "-audiodev", "none,id=fsi",
               "-plugin", str(plugin), "-d", "unimp,guest_errors", "-D", str(out / "qemu.log")]
        sd_image = getattr(args, "sd_image", None)
        if sd_image:
            import shutil
            card = work / "sd.img"
            shutil.copyfile(sd_image.resolve(),card)
            from dp5_sd_inspect import inspect
            expected_sd=inspect(card.read_bytes())
            (out/"sd-expected.json").write_text(json.dumps(expected_sd,indent=2))
            print("SD expected:",json.dumps(expected_sd),flush=True)
            cmd[2] += f",sd={card},sd-ro={'off' if args.sd_write_test else 'on'}"
        fixture = getattr(args, "fugue_fixture", None)
        if fixture:
            # Only the disposable test image is loaded into emulator backing
            # memory above Linux's 8 MiB and the boot staging area.
            fixture = fixture.resolve()
            size = fixture.stat().st_size
            if not size or size > 0x300000 or size % 0x20000:
                raise ValueError("invalid synthetic Fugue fixture size")
            import shutil
            storage = work / "fugue-fixture.bin"
            shutil.copyfile(fixture, storage)
            cmd += ["-device", f"loader,file={storage},addr=0x0cc00000,force-raw=on"]
        usb_port = None
        if args.usbip:
            from exqlem_usbnet import free_port
            usb_port = free_port()
            cmd[2] += ",usbbridge=usb0"
            cmd += ["-chardev", f"socket,id=usb0,host=127.0.0.1,port={usb_port},server=on,wait=off,nodelay=on"]
        container = "dp5-exqlem-" + work.name if args.image else None
        if container:
            cmd = docker_command(args.image, container, root, work, out, env, cmd)
        (out / "command.json").write_text(json.dumps(cmd, indent=2))
        with (out / "qemu.stderr").open("w") as log:
            proc = subprocess.Popen(cmd, cwd=root, env=env, stderr=log)
            qmp = None
            try:
                qmp = QMP(work / "qmp.sock", proc)
                if fixture or sd_image:
                    qmp.vram = 0x0c000000 + args.ram_mib * 1024 * 1024 - 0x60000
                    qmp.compact_console = True
                elif args.usbip or args.x11:
                    qmp.vram = 0x0cf00000
                enter_library(qmp, out)
                # The new record is appended; use the same row selection
                # strategy as the previously green EXPLR integration test.
                for _ in range(len(report["ids"]) + 1):
                    qmp.press("up", .35)
                for _ in range(report["ids"].index("DP5LP")):
                    qmp.press("down", .5)
                qmp.shot(out, "dp5lp-selected")
                qmp.press("ret", .5)
                if args.handoff_only:
                    verify_handoff(qmp, out, args.package.resolve())
                    return
                # Not enough to see the D01 loader or a PC in the kernel.
                # Require the marker emitted by a real BusyBox shell in /init.
                boot_text=wait_console(qmp, out, glyphs, userspace_ready,
                             "linux-userspace", 360)
                if sd_image:
                    # Query the saved *guest-read* sector proof after the
                    # shell starts. A fast boot may scroll past early logs.
                    for key in "sdprobe":
                        qmp.press(key, .35, hold=.45)
                    qmp.press("ret", .5)
                    observed=wait_console(qmp,out,glyphs,
                        lambda t: "DP5 SD BOOT PROOF END" in t,
                        "linux-sd-boot-proof",60)
                    import re
                    assert "SD BPB hash="+expected_sd["bpb_hash"] in observed, observed
                    for label in ("ROOT","APPS"):
                        matches=re.findall(r"SD "+label+r" lba=(\d+) hash=([0-9a-f]{8})",observed)
                        assert matches and all(int(lba)==expected_sd[label.lower()+"_lba"] and h==expected_sd[label.lower()+"_hash"] for lba,h in matches), (label,matches,expected_sd)
                    assert "DP5 BUSYBOX bytes="+str(expected_sd["files"]["BUSYBOX.BIN"]) in observed,observed
                    print("DP5 SD SECTOR AND MOUNTED PACKAGE PASS",flush=True)
                (out / "linux-boot.json").write_text(json.dumps({
                    "boot": "stock ROM Library -> DP5LP -> Linux -> BusyBox",
                    "machine": "sh4a_nofpueb",
                    "kernel_sha256": report["kernel_sha256"],
                    "interactive_command": "pending"}, indent=2))
                if args.x11:
                    assert "DP5 X11 SUPERVISOR PASS" in boot_text, boot_text
                print("DP5 LINUX USERSPACE BOOT PASS", flush=True)
                if not args.x11:
                    def compiler_ready(text):
                        if "SH4CC NATIVE CHECK FAILED" in text:
                            raise RuntimeError("native SH4CC compile/link/run failed")
                        return compiler_completed(text)
                    wait_console(qmp, out, glyphs, compiler_ready, "linux-sh4cc", 120)
                    (out / "sh4cc-verified.json").write_text(json.dumps({
                        "compiler": "native Neptune SH4CC",
                        "source": "/examples/hello.c",
                        "output": HELLO_OUTPUT, "exit_status": 42,
                        "examples": list(C_EXAMPLES)}, indent=2))
                    print("DP5 NATIVE SH4CC COMPILE LINK RUN PASS", flush=True)
                    def java_ready(text):
                        if "SH4JC JVM NATIVE CHECK FAILED" in text:
                            raise RuntimeError("native SH4JC/JVM compile/run failed")
                        return java_completed(text)
                    wait_console(qmp, out, glyphs, java_ready, "linux-sh4java", 180)
                    (out / "sh4java-verified.json").write_text(json.dumps({
                        "compiler": "native Neptune SH4JC", "vm": "native SH4JVM",
                        "source": "/examples/Hello.java", "output": JAVA_OUTPUT}, indent=2))
                    print("DP5 NATIVE JAVA COMPILE AND JVM RUN PASS", flush=True)
                # Exercise the actual KEYSC -> tty -> BusyBox -> LCD path.
                # AUDIO/F12 maps to space in this DP5 keyboard driver.
                for key in ["e", "c", "h", "o", "f12", "e", "x", "q", "l", "e", "m", "ret"]:
                    qmp.press(key, .30)
                wait_console(qmp, out, glyphs, shell_command_completed,
                             "linux-shell", 60)
                (out / "verified.json").write_text(json.dumps({
                    "boot": "stock ROM Library -> DP5LP -> Linux -> BusyBox",
                    "kernel_sha256": report["kernel_sha256"],
                    "machine": "sh4a_nofpueb",
                    "storage_transport": "SDHI PIO" if sd_image else "synthetic Fugue fixture" if fixture else "embedded initramfs",
                    "ram_budget_mib": args.ram_mib if (sd_image or fixture) else None,
                    **({} if args.x11 else {
                        "native_compiler": "sh4cc + shlink",
                        "compiled_program_output": HELLO_OUTPUT,
                        "compiled_program_exit_status": 42,
                        "native_java": "sh4jc + sh4jvm",
                        "java_output": JAVA_OUTPUT}),
                    "interactive_command": COMMAND,
                    "interactive_output": "exqlem"}, indent=2))
                print("EXQLEM DP5 LINUX BOOT AND INTERACTIVE SHELL PASS", flush=True)
                if args.usbip and not args.x11:
                    from exqlem_usbnet import verify_usbnet
                    def start_telnet():
                        for key in ["u", "s", "b", "n", "e", "t", "f12",
                                    "t", "e", "l", "n", "e", "t", "ret"]:
                            qmp.press(key, .30)
                        qmp.shot(out, "usb-telnet-start")
                    verify_usbnet(usb_port, args.usbip, args.usb_tools, out, start_telnet)
                    qmp.shot(out, "linux-usbnet")
                if args.ccomp:
                    from exqlem_ccomp import verify_ccomp
                    verify_ccomp(qmp, out, glyphs, wait_console)
                if args.sd_write_test:
                    for key in "sdtest":
                        qmp.press(key, .35, hold=.45)
                    qmp.press("ret", .5)
                    wait_console(qmp, out, glyphs,
                                 lambda t: "DP5 SD PERSISTENCE PASS" in t,
                                 "linux-sd-persistence", 90)
                    (out/"sd-guest-write-pass").write_text("DP5 SD PERSISTENCE PASS\n")
                if args.x11:
                    from exqlem_x11 import verify_x11
                    if args.usbip:
                        from exqlem_usbnet import verify_usbnet
                        def guest_command(words, marker, name):
                            for key in words:
                                qmp.press("f12" if key == " " else key, .5, hold=.45)
                            qmp.press("ret", .5)
                            wait_console(qmp, out, glyphs,
                                         lambda t: marker in t, name, 90)
                        guest_command("usbnet probe", "DP5 USB PROBE READY", "usb-probe-ready")
                        def stop_http():
                            guest_command("usbnet quiet", "DP5 USB PROBE STOPPED", "usb-probe-stopped")
                        def desktop(live_ping):
                            verify_x11(qmp,out,glyphs,wait_console,ram_mib=args.ram_mib,
                                       network_probe=live_ping, sd_swap=getattr(args,"sd_swap",False),
                                       desktop_dev=getattr(args,"desktop_dev",False),
                                       sntp_test=getattr(args,"sntp_test",False))
                        verify_usbnet(usb_port,args.usbip,args.usb_tools,out,
                                      desktop=desktop,stop_http=stop_http,
                                      desktop_dev=getattr(args,"desktop_dev",False),
                                      sntp_test=getattr(args,"sntp_test",False))
                    else:
                        verify_x11(qmp,out,glyphs,wait_console,ram_mib=args.ram_mib,
                                   sd_swap=getattr(args,"sd_swap",False))
            finally:
                if qmp is not None:
                    try:
                        qmp.shot(out, "final")
                        (out / "registers.txt").write_text(qmp.hmp("info registers"))
                        (out / "tlb.txt").write_text(qmp.hmp("info tlb"))
                        if args.system_map:
                            retain_printk(qmp, out, args.system_map)
                    except (OSError, EOFError, RuntimeError) as exc:
                        print("final diagnostics:", exc, flush=True)
                    try:
                        qmp.command("quit")
                    except (OSError, EOFError, RuntimeError):
                        pass
                    qmp.close()
                if args.sd_write_test and qmp is not None:
                    # Wait for the QMP quit to close the writable backing file.
                    try:
                        proc.wait(15)
                    except subprocess.TimeoutExpired:
                        pass
                if container:
                    subprocess.run(["docker", "rm", "-f", container],
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                   check=False, timeout=30)
                if proc.poll() is None:
                    proc.terminate()
                    try:
                        proc.wait(10)
                    except subprocess.TimeoutExpired:
                        proc.kill()
                        proc.wait()
                if args.sd_write_test and sd_image:
                    import shutil
                    shutil.copyfile(card, out / "sd-persist.img")


def retain_printk(qmp, out, system_map):
    """Retain the fixed 4 KiB DP5 printk text ring and resolve addresses."""
    import bisect
    symbols = sorted((int(p[0], 16), p[2]) for line in system_map.read_text().splitlines()
                     if len(p := line.split()) == 3)
    addresses = [a for a, _ in symbols]
    log = next(a for a, name in symbols if name == "__log_buf")
    raw = qmp.read_phys(out, log & 0x1fffffff, 4096, "kernel-printk.bin")
    strings = [m.decode("ascii") for m in re.findall(rb"[ -~]{5,}", raw)]
    trace = []
    for value in re.findall(rb"\[<(8c[0-9a-fA-F]{6})>\]", raw):
        address = int(value, 16)
        i = bisect.bisect_right(addresses, address) - 1
        if i >= 0:
            base, name = symbols[i]
            trace.append(f"{address:08x} {name}+0x{address-base:x}")
    (out / "kernel-printk.txt").write_text("\n".join(strings + ["", "Resolved addresses:"] + trace) + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--system-map", type=Path, help="retain kernel printk ring and symbolize panic addresses")
    parser.add_argument("--image", help="already pulled ExQlem Docker image or ID")
    for name in ("qemu","plugin"):
        parser.add_argument("--"+name,type=Path)
    for name in ("fixture","package","out"):
        parser.add_argument("--"+name,type=Path,required=True)
    parser.add_argument("--handoff-only", action="store_true",
                        help="run the distinct diagnostic payload, never count as Linux")
    parser.add_argument("--ccomp", action="store_true")
    parser.add_argument("--x11", action="store_true",
                        help="test independent TinyX/CATWM graphical profile")
    parser.add_argument("--ram-mib", type=int, choices=(4,5,6,8), default=8, help="match configured Linux RAM and VRAM address")
    parser.add_argument("--sd-image", type=Path, help="disposable native SDHI backing image; requires --x11")
    parser.add_argument("--sd-write-test", action="store_true", help="enable persistence test on a copied SD image")
    parser.add_argument("--sd-swap", action="store_true", help="expect 16 MiB swap on SD partition 3")
    parser.add_argument("--sntp-test", action="store_true", help="on-demand SNTP demo with USB host time source")
    parser.add_argument("--desktop-dev", action="store_true", help="require touchscreen/native C development test")
    parser.add_argument("--fugue-fixture", type=Path,
                        help="emulator-only synthetic storage above the guest RAM; requires --x11")
    parser.add_argument("--usbip", type=Path)
    parser.add_argument("--usb-tools", type=Path)
    args = parser.parse_args()
    if args.image and (args.qemu or args.plugin):
        parser.error("--image cannot be combined with --qemu or --plugin")
    if not args.image and not (args.qemu and args.plugin):
        parser.error("provide --image or both --qemu and --plugin")
    if bool(args.usbip) != bool(args.usb_tools) or (args.usbip and args.handoff_only):
        parser.error("--usbip and --usb-tools are required together for Linux USB networking")
    if args.sd_image and (args.fugue_fixture or not args.x11 or args.handoff_only):
        parser.error("--sd-image requires --x11 and excludes --fugue-fixture")
    if args.sd_write_test and not args.sd_image:
        parser.error("--sd-write-test requires --sd-image")
    if args.sntp_test and not (args.sd_image and args.sd_write_test and args.x11 and args.ram_mib == 8 and args.usbip and not args.desktop_dev):
        parser.error("--sntp-test requires the 8 MiB networked writable SD profile without --desktop-dev")
    if args.desktop_dev and not (args.sd_image and args.sd_write_test and args.x11 and args.ram_mib == 8 and args.usbip):
        parser.error("--desktop-dev requires the 8 MiB networked writable SD profile")
    if args.sd_swap and not (args.sd_image and args.sd_write_test and args.x11 and args.ram_mib == 4):
        parser.error("--sd-swap requires a writable disposable 4 MiB X11 SD image")
    if args.fugue_fixture and (not args.x11 or args.handoff_only):
        parser.error("--fugue-fixture requires the X11 Linux test")
    boot(args)


if __name__ == "__main__":
    main()
