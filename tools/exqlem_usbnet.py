#!/usr/bin/env python3
"""Real guest USB descriptors -> ExQlem bridge -> Linux vhci/cdc_ether -> IP.
No socket forwarding, QEMU netdev, synthetic descriptor or host-side server.
"""
import json
import os
from pathlib import Path
import secrets
import socket
import subprocess
import sys
import time

HOST_IP = "192.168.77.1"
GUEST_IP = "192.168.77.2"


def free_port():
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def interfaces():
    return {p.name for p in Path("/sys/class/net").iterdir()
            if (p / "device/driver").is_symlink() and
            (p / "device/driver").resolve().name == "cdc_ether"}


def verify_usbnet(port, usbip, tools, out):
    tools = tools.resolve()
    usbip = str(usbip.resolve())
    sys.path.insert(0, str(tools))
    from usbhost import UsbHost, read_guest_descriptors

    def run(*cmd, timeout=30):
        result = subprocess.run(cmd, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, text=True, timeout=timeout)
        with (out / "usbnet-host.log").open("a") as log:
            log.write("$ " + " ".join(cmd) + "\n" + result.stdout)
        if result.returncode:
            raise RuntimeError(f"{cmd}: {result.returncode}: {result.stdout}")
        return result.stdout

    baseline = interfaces()
    ns = "dp5-usb-" + str(os.getpid())
    bridge = None
    attached = False
    ns_created = False
    # The first and only VBUS connection occurs after Linux reached its shell.
    with socket.create_connection(("127.0.0.1", port), timeout=10) as sock:
        sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        time.sleep(2)
        h = UsbHost(sock, timeout=20)
        device, config = read_guest_descriptors(h, required_bulk={0x02, 0x81})
        assert device[8:12] == bytes.fromhex("2505a1a4"), device.hex()
        assert bytes.fromhex("090400000002060000") in config, config.hex()
        assert bytes.fromhex("09040101020a000000") in config, config.hex()
        (out / "usb-descriptors.json").write_text(json.dumps({
            "device": device.hex(), "config": config.hex()}, indent=2))
        with (out / "usbip-bridge.log").open("w") as log:
            bridge = subprocess.Popen([sys.executable, "-u", str(tools / "usbip_bridge.py"),
                                       "--fd", str(sock.fileno()), "--device", device.hex(),
                                       "--config", config.hex()], pass_fds=(sock.fileno(),),
                                      stdout=log, stderr=subprocess.STDOUT)
        # Retain exactly one connected transport; never reconnect the
        # bridge just to enumerate it again.
    try:
        deadline = time.monotonic() + 15
        while "USB/IP READY" not in (out / "usbip-bridge.log").read_text():
            if bridge.poll() is not None or time.monotonic() >= deadline:
                raise RuntimeError("USB/IP bridge not ready")
            time.sleep(.2)
        run(usbip, "list", "-r", "127.0.0.1")
        run("sudo", usbip, "attach", "-r", "127.0.0.1", "-b", "1-1")
        attached = True
        deadline = time.monotonic() + 30
        while True:
            new = interfaces() - baseline
            if len(new) == 1:
                iface = new.pop()
                break
            if len(new) > 1 or time.monotonic() >= deadline:
                raise RuntimeError(f"expected one new cdc_ether interface, got {new}")
            time.sleep(.5)
        run("lsusb", "-t")
        run("sudo", usbip, "port")
        run("ip", "-details", "link", "show", "dev", iface)
        run("sudo", "ip", "netns", "add", ns)
        ns_created = True
        run("sudo", "ip", "link", "set", iface, "netns", ns)
        prefix = ("sudo", "ip", "netns", "exec", ns)
        run(*prefix, "ip", "addr", "add", HOST_IP + "/24", "dev", iface)
        run(*prefix, "ip", "link", "set", iface, "up")
        run(*prefix, "ip", "route", "get", GUEST_IP)
        run(*prefix, "ping", "-I", iface, "-c", "3", "-W", "5", GUEST_IP, timeout=25)
        nonce = secrets.token_hex(16)
        body = run(*prefix, "curl", "--noproxy", "*", "--interface", iface,
                   "--fail", "--silent", "--show-error", "--max-time", "25",
                   f"http://{GUEST_IP}:8080/cgi-bin/probe?{nonce}", timeout=30)
        assert f"nonce={nonce}" in body.splitlines(), body
        assert "machine=sh4a_nofpueb" in body.splitlines(), body
        assert "DP5 USB HTTP" in body.splitlines(), body
        assert any(line.strip().startswith("usb0:") for line in body.splitlines()), body
        (out / "usb-http-response.txt").write_text(body)
        (out / "usbnet-verified.json").write_text(json.dumps({
            "transport": "SH7305 USB device FIFO -> USB/IP -> native Linux cdc_ether",
            "host": HOST_IP, "guest": GUEST_IP, "interface": iface,
            "ping": "passed", "http_nonce": nonce, "http": "passed"}, indent=2))
        print("DP5 USB CDC ETHERNET ICMP AND TCP HTTP PASS", flush=True)
    finally:
        if ns_created:
            try:
                run("sudo", "ip", "netns", "del", ns)
            except Exception as exc:
                print("netns cleanup:", exc, flush=True)
        if attached:
            try:
                # The runner is disposable. Detach the port for our busid only.
                status = run("sudo", usbip, "port")
                import re
                for block in re.split(r"(?=^Port \d+:)", status, flags=re.M):
                    if "127.0.0.1" in block and "1-1" in block:
                        match = re.match(r"Port (\d+):", block)
                        if match:
                            run("sudo", usbip, "detach", "-p", str(int(match[1])))
            except Exception as exc:
                print("USB/IP cleanup:", exc, flush=True)
        if bridge is not None and bridge.poll() is None:
            bridge.terminate()
            try:
                bridge.wait(5)
            except subprocess.TimeoutExpired:
                bridge.kill()
                bridge.wait()
