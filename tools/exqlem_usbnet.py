#!/usr/bin/env python3
"""Real guest USB descriptors -> ExQlem bridge -> Linux vhci/cdc_ether -> IP.
No socket forwarding, QEMU netdev, synthetic descriptor or host-side server.
"""
import argparse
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


def telnet_probe(token):
    """Tiny Telnet client for an isolated CI-only, explicitly enabled shell.

    Refuse negotiation options we don't implement, except server echo/SGA.
    Require actual command output, not the echoed command input.
    """
    import re
    a = int(token, 16)
    expected = f"DP5-TELNET-{a + 17}".encode()
    command = f"echo DP5-TELNET-$(({a}+17)); uname -m; exit\r\n".encode()
    assert expected not in command
    transcript = bytearray()
    pending = bytearray()
    deadline = time.monotonic() + 30
    sock = None
    while time.monotonic() < deadline:
        try:
            sock = socket.create_connection((GUEST_IP, 2323), timeout=3)
            break
        except OSError:
            time.sleep(.5)
    if sock is None:
        raise RuntimeError("guest telnetd not listening")
    sent = False
    with sock:
        sock.settimeout(2)
        while time.monotonic() < deadline:
            try:
                data = sock.recv(4096)
            except socket.timeout:
                continue
            if not data:
                break
            pending.extend(data)
            while pending:
                if pending[0] != 255:
                    transcript.append(pending.pop(0))
                    continue
                if len(pending) < 2:
                    break
                op = pending[1]
                if op in (251, 252, 253, 254):
                    if len(pending) < 3:
                        break
                    option = pending[2]
                    if op == 251:  # WILL
                        sock.sendall(bytes((255, 253 if option in (1, 3) else 254, option)))
                    elif op == 253:  # DO
                        sock.sendall(bytes((255, 251 if option == 3 else 252, option)))
                    del pending[:3]
                elif op == 250:
                    end = pending.find(b"\xff\xf0", 2)
                    if end < 0:
                        break
                    del pending[:end+2]
                elif op == 255:
                    transcript.append(255)
                    del pending[:2]
                else:
                    del pending[:2]
            if not sent and re.search(rb"(?:^|[\r\n])# ?", transcript):
                sock.sendall(command)
                sent = True
    sys.stdout.write(transcript.decode("ascii", "replace"))
    lines = transcript.replace(b"\r", b"").splitlines()
    assert sent and expected in lines and b"sh4a_nofpueb" in lines, transcript
    print("DP5 REMOTE TELNET SHELL PASS")


def verify_usbnet(port, usbip, tools, out, start_telnet):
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
        # Enable telnet only after the interface has been isolated and
        # IP/HTTP were proven. Activation uses the actual guest keyboard.
        start_telnet()
        token = secrets.token_hex(3)
        telnet = run(*prefix, sys.executable, str(Path(__file__).resolve()),
                     "--telnet-probe", token, timeout=70)
        assert "DP5 REMOTE TELNET SHELL PASS" in telnet, telnet
        (out / "usb-telnet-transcript.txt").write_text(telnet)
        (out / "usbnet-verified.json").write_text(json.dumps({
            "transport": "SH7305 USB device FIFO -> USB/IP -> native Linux cdc_ether",
            "host": HOST_IP, "guest": GUEST_IP, "interface": iface,
            "ping": "passed", "http_nonce": nonce, "http": "passed",
            "telnet": "passed", "telnet_token": token}, indent=2))
        print("DP5 USB CDC ETHERNET ICMP TCP HTTP AND TELNET PASS", flush=True)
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


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--telnet-probe", required=True)
    args = parser.parse_args()
    telnet_probe(args.telnet_probe)
