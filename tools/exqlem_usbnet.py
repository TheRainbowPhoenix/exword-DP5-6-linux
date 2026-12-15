#!/usr/bin/env python3
"""Real guest USB descriptors -> ExQlem bridge -> Linux vhci/cdc_ether -> IP.
No socket forwarding, QEMU netdev or synthetic descriptor. Outbound test
uses a distinct routed namespace hosting bounded DNS/HTTP/TCP services.
"""
import argparse
import json
import os
from pathlib import Path
import re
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
    found = {}
    for p in Path("/sys/class/net").iterdir():
        try:
            if ((p / "device/driver").resolve(strict=True).name == "cdc_ether" and
                    (p / "address").read_text().strip() == "02:00:00:00:77:01"):
                found[int((p / "ifindex").read_text())] = p.name
        except (FileNotFoundError, OSError):
            # udev can rename usb0 to enx... while sysfs is being scanned.
            continue
    return found


def telnet_probe(token, outbound=False, showcase=False):
    """Tiny Telnet client for an isolated CI-only, explicitly enabled shell.

    Refuse negotiation options we don't implement, except server echo/SGA.
    Require actual command output, not the echoed command input.
    """
    import re
    a = int(token, 16)
    expected = f"DP5-TELNET-{a + 17}".encode()
    extra = (f"/bin/usbnet-test {token}; rc=$?; "
             "echo DP5-OUTBOUND-STATUS-$rc; " if outbound else "")
    if showcase:
        extra = "/bin/usb-echo-test; rc=$?; echo DP5-ECHO-STATUS-$rc; "
    command = f"echo DP5-TELNET-$(({a}+17)); uname -m; {extra}exit\r\n".encode()
    assert expected not in command
    transcript = bytearray()
    pending = bytearray()
    deadline = time.monotonic() + (180 if showcase else 120 if outbound else 30)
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
    closed = False
    with sock:
        sock.settimeout(2)
        while time.monotonic() < deadline:
            try:
                data = sock.recv(4096)
            except socket.timeout:
                continue
            if not data:
                closed = True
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
    if outbound:
        assert closed, "outbound shell timed out before exiting"
        assert b"DP5-OUTBOUND-STATUS-0" in lines, transcript
        for marker in (b"DP5 LEGACY SLEEP AND WATCHDOG PASS",
                       b"DP5 LOCAL INTERVAL TIMER PASS", b"DP5 GATEWAY PING PASS",
                       b"DP5 ROUTED PING PASS",
                       b"DP5 DNS AND NAME PING PASS", b"DP5 OUTBOUND PASS",
                       f"DP5 HTTP {token}".encode(), f"DP5 TCP {token}".encode(),
                       f"DP5 TELNET {token}".encode()):
            assert marker in lines, (marker, transcript)
        assert b"192.168.77.2" in transcript and b"198.18.0.2" in transcript
        print("DP5 OUTBOUND GUEST COMMANDS PASS")
    if showcase:
        assert closed and b"DP5-ECHO-STATUS-0" in lines, transcript
        for marker in (b"SH4CC ECHO COMPILED", b"SH4JC ECHO COMPILED",
                       b"SH4CC ECHO LISTEN 9090", b"SH4CC ECHO PASS",
                       b"SH4JC ECHO LISTEN 9091", b"SH4JC ECHO PASS",
                       b"DP5 NATIVE ECHO SHOWCASE PASS"):
            assert marker in lines, (marker, transcript)
        print("DP5 NATIVE C AND JAVA ECHO SERVERS PASS")


def wait_usbip_import(run, usbip, timeout=15):
    """Wait for the host's asynchronous VHCI enumeration, never reattach."""
    deadline = time.monotonic() + timeout
    last = ""
    while True:
        try:
            last = run("sudo", usbip, "port", timeout=5)
        except RuntimeError as exc:
            last = str(exc)
            # libusbip can race the sysfs status/USB device tree immediately
            # after attach. Do not hide unrelated command failures.
            if "open vhci_driver" not in last and "list imported devices" not in last:
                raise
        else:
            if re.search(r"\busbip://127\.0\.0\.1(?::\d+)?/1-1(?:\s|$)", last):
                return last
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise RuntimeError("host USB/IP import did not settle: " + last)
        time.sleep(min(.25, remaining))


def wait_desktop_http(run, prefix, webproc, payload, timeout=20):
    """Prove the host-local HTTP endpoint before entering the guest desktop."""
    deadline = time.monotonic() + timeout
    last = "no response"
    while True:
        if webproc.poll() is not None:
            raise RuntimeError(f"desktop HTTP server exited: {webproc.returncode}")
        try:
            body = run(*prefix, "curl", "--noproxy", "*", "--fail", "--silent",
                       "--show-error", "--connect-timeout", "2", "--max-time", "3",
                       f"http://{HOST_IP}:8081/", timeout=5)
        except (RuntimeError, subprocess.TimeoutExpired) as exc:
            last = str(exc)
        else:
            if body == payload:
                return
            last = f"unexpected HTTP response: {body!r}"
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise RuntimeError("desktop HTTP readiness failed: " + last)
        time.sleep(min(.25, remaining))


def verify_usbnet(port, usbip, tools, out, start_telnet=None, desktop=None, stop_http=None, desktop_dev=False, sntp_test=False):
    tools = tools.resolve()
    usbip = str(usbip.resolve())
    sys.path.insert(0, str(tools))
    from usbhost import UsbHost, read_guest_descriptors

    def run(*cmd, timeout=30):
        with (out / "usbnet-host.log").open("a") as log:
            log.write("$ " + " ".join(cmd) + "\n")
            log.flush()
            try:
                result = subprocess.run(cmd, stdout=subprocess.PIPE,
                                        stderr=subprocess.STDOUT, text=True, timeout=timeout)
            except subprocess.TimeoutExpired as exc:
                log.write(f"TIMEOUT after {timeout}s: {exc.output!r}\n")
                raise
            log.write(result.stdout)
        if result.returncode:
            raise RuntimeError(f"{cmd}: {result.returncode}: {result.stdout}")
        return result.stdout

    baseline = set(interfaces())
    ns = "dp5-usb-" + str(os.getpid())
    bridge = None
    attached = False
    ns_created = False
    upstream = "dp5-wan-" + str(os.getpid())
    upstream_created = False
    server = None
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
        wait_usbip_import(run, usbip)
        run("lsusb", "-t")
        run("sudo", "ip", "netns", "add", ns)
        ns_created = True
        # The host may rename usb0 to enx020000007701 asynchronously.
        # Identify this device by its live cdc_ether driver, MAC and ifindex,
        # not a transient name. Settle udev, then move and rename atomically.
        run("sudo", "udevadm", "settle", "--timeout=15", timeout=20)
        deadline = time.monotonic() + 30
        previous = None
        iface = "dp5usb0"
        while time.monotonic() < deadline:
            new = {i: name for i, name in interfaces().items() if i not in baseline}
            if len(new) > 1:
                raise RuntimeError(f"multiple new matching cdc_ether interfaces: {new}")
            if len(new) == 1 and new == previous:
                original = next(iter(new.values()))
                try:
                    run("sudo", "ip", "link", "set", "dev", original,
                        "netns", ns, "name", iface)
                    break
                except RuntimeError as exc:
                    if not any(msg in str(exc) for msg in ("Cannot find device", "does not exist")):
                        raise
            previous = new
            time.sleep(.5)
        else:
            raise RuntimeError("no stable new cdc_ether interface")
        prefix = ("sudo", "ip", "netns", "exec", ns)
        # A fresh netns has lo DOWN. Linux routes requests to its own
        # interface address through lo, even when dp5usb0 is UP.
        run(*prefix, "ip", "link", "set", "lo", "up")
        link = run(*prefix, "ip", "-details", "link", "show", "dev", iface)
        assert "02:00:00:00:77:01" in link, link
        run(*prefix, "ip", "addr", "add", HOST_IP + "/24", "dev", iface)
        run(*prefix, "ip", "link", "set", iface, "up")
        run(*prefix, "ip", "route", "get", GUEST_IP)
        for payload in (56, 470, 1200):
            run(*prefix, "ping", "-I", iface, "-c", "3", "-W", "5",
                "-s", str(payload), GUEST_IP, timeout=25)
        nonce = secrets.token_hex(16)
        body = run(*prefix, "curl", "--noproxy", "*", "--interface", iface,
                   "--fail", "--silent", "--show-error", "--max-time", "25",
                   f"http://{GUEST_IP}:8080/cgi-bin/probe?{nonce}", timeout=30)
        (out / "usb-http-response.txt").write_text(body)
        assert f"nonce={nonce}" in body.splitlines(), body
        assert "machine=sh4a_nofpueb" in body.splitlines(), body
        assert "DP5 USB HTTP" in body.splitlines(), body
        assert any(line.strip().startswith("usb0:") for line in body.splitlines()), body
        if desktop is not None:
            # The low-memory desktop needs no persistent HTTP/telnet daemon.
            # Keep the actual vhci/cdc_ether connection and namespace alive.
            if stop_http is None:
                raise RuntimeError("desktop network test requires server cleanup")
            stop_http()
            def live_ping():
                run(*prefix, "ping", "-I", iface, "-c", "3", "-W", "5",
                    "-s", "1200", GUEST_IP, timeout=30)
            if sntp_test:
                from exqlem_sntp import host_sntp
                with host_sntp(prefix, out):
                    desktop(live_ping)
            elif desktop_dev:
                webroot=out/"js-http-root"
                webroot.mkdir(exist_ok=True)
                payload="DP5-JS-"+secrets.token_hex(8)+"\n"
                (webroot/"index.html").write_text(payload)
                (out/"js-http-expected.txt").write_text(payload)
                multi="DP5-MULTI-"+secrets.token_hex(6)+"\n"
                (webroot/"multi.txt").write_text(multi)
                (out/"multi-http-expected.txt").write_text(multi)
                with (out/"js-http-host.log").open("w") as log:
                    webproc=subprocess.Popen([*prefix,sys.executable,"-u",str(Path(__file__).with_name("exqlem_desktop_http.py").resolve()),
                        HOST_IP,"8081",str(webroot.resolve())],
                        stdout=log,stderr=subprocess.STDOUT)
                    try:
                        run(*prefix, "ip", "route", "get", HOST_IP)
                        wait_desktop_http(run, prefix, webproc, payload)
                        print("DP5 DESKTOP HOST HTTP NONCE READY", flush=True)
                        desktop(live_ping)
                        # Host self-readiness is NOT guest networking proof.
                        # Require a successful HTTP request from the guest
                        # address in addition to the persisted nonce check.
                        log.flush()
                        requests=(out/"js-http-host.log").read_text()
                        assert any(line.startswith(GUEST_IP+" - - ") and
                                   '"GET / HTTP/1.0" 200' in line
                                   for line in requests.splitlines()), requests
                        print("DP5 JS HTTP REQUEST FROM GUEST PASS",flush=True)
                        # Match the guest-origin network traffic to the
                        # exact same host-time interval as the LCD proof.
                        import re
                        evidence=json.loads((out/"x11-multitask.json").read_text())
                        hits=[]
                        for entry in requests.splitlines():
                            match=re.fullmatch(r'DP5 HTTP ([0-9.]+) '+re.escape(GUEST_IP)+r' GET /multi\.txt\?seq=(\d+) 200',entry)
                            if match:
                                hits.append((float(match[1]),int(match[2])))
                        intervals=evidence["intervals"]
                        assert len(intervals)==2
                        seqs={seq for when,seq in hits if intervals[0]["start"]<=when<=intervals[-1]["end"]}
                        assert len(seqs)>=2, ("missing concurrent guest HTTP requests",intervals,hits)
                        evidence["guest_http_sequences"]=sorted(seqs)
                        (out/"x11-multitask.json").write_text(json.dumps(evidence,indent=2))
                        print("DP5 CONCURRENT GUEST HTTP REQUESTS PASS",sorted(seqs),flush=True)
                    finally:
                        for pid in run("sudo","ip","netns","pids",ns).split():
                            run("sudo","kill","-TERM",pid)
                        webproc.wait(timeout=10)
            else:
                desktop(live_ping)
            (out / "usbnet-verified.json").write_text(json.dumps({
                "transport": "SH7305 USB device FIFO -> USB/IP -> native Linux cdc_ether",
                "host": HOST_IP, "guest": GUEST_IP, "interface": iface,
                "ping": "passed", "http_nonce": nonce, "http": "passed",
                "ping_during_x11": "passed"}, indent=2))
            print("DP5 USB CDC ETHERNET IPV4 TCP AND X11 PASS", flush=True)
            return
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
            "ping": "passed", "ping_payloads": [56, 470, 1200],
            "http_nonce": nonce, "http": "passed",
            "telnet": "passed", "telnet_token": token}, indent=2))
        print("DP5 USB CDC ETHERNET ICMP TCP HTTP AND TELNET PASS", flush=True)
        # Simulated upstream Ethernet: distinct L3 network, reached only
        # through actual router forwarding. No access to runner's real LAN.
        run("sudo", "ip", "netns", "add", upstream)
        upstream_created = True
        run("sudo", "ip", "-n", ns, "link", "add", "dp5wan0",
            "type", "veth", "peer", "name", "dp5srv0", "netns", upstream)
        run("sudo", "ip", "-n", ns, "addr", "add", "198.18.0.1/24", "dev", "dp5wan0")
        run("sudo", "ip", "-n", ns, "link", "set", "dp5wan0", "up")
        run("sudo", "ip", "-n", upstream, "addr", "add", "198.18.0.2/24", "dev", "dp5srv0")
        run("sudo", "ip", "-n", upstream, "link", "set", "dp5srv0", "up")
        run("sudo", "ip", "-n", upstream, "link", "set", "lo", "up")
        run("sudo", "ip", "-n", upstream, "route", "add", "192.168.77.0/24",
            "via", "198.18.0.1")
        run(*prefix, "sysctl", "-w", "net.ipv4.ip_forward=1")
        run("sudo", "ip", "-n", ns, "route", "show")
        run("sudo", "ip", "-n", upstream, "route", "show")
        token = secrets.token_hex(3)  # fit the guest's 32-bit signed ash arithmetic
        server_log = out / "usb-upstream-services.jsonl"
        with server_log.open("w") as log:
            server = subprocess.Popen(["sudo", "ip", "netns", "exec", upstream,
                                       sys.executable, "-u",
                                       str(Path(__file__).with_name("exqlem_upstream.py").resolve()),
                                       token], stdout=log, stderr=subprocess.STDOUT)
        deadline = time.monotonic() + 15
        while '"event": "ready"' not in server_log.read_text():
            if server.poll() is not None or time.monotonic() >= deadline:
                raise RuntimeError("upstream DNS/HTTP/TCP services not ready")
            time.sleep(.2)
        try:
            transcript = run(*prefix, sys.executable, str(Path(__file__).resolve()),
                             "--outbound-probe", token, timeout=150)
        except RuntimeError as exc:
            (out / "usb-outbound-failure.txt").write_text(str(exc))
            # Capture before deleting the network/terminating the guest.
            for namespace in (ns, upstream):
                run("sudo", "ip", "-n", namespace, "-s", "link", "show")
                run("sudo", "ip", "-n", namespace, "neigh", "show")
            raise
        (out / "usb-outbound-transcript.txt").write_text(transcript)
        assert "DP5 OUTBOUND GUEST COMMANDS PASS" in transcript
        events = [json.loads(line) for line in server_log.read_text().splitlines()]
        assert any(e.get("event") == "dns" and e.get("peer") == GUEST_IP and
                   e.get("name") == token + ".dp5.test" and e.get("answer") == "198.18.0.2"
                   for e in events), events
        for kind in ("http", "tcp", "telnet"):
            assert any(e.get("event") == kind and e.get("peer") == GUEST_IP and
                       e.get("token") == token for e in events), events
        (out / "usb-outbound-verified.json").write_text(json.dumps({
            "guest": GUEST_IP, "gateway": HOST_IP, "upstream": "198.18.0.2",
            "topology": "USB CDC ECM -> native runner IP forwarding -> isolated veth Ethernet",
            "legacy_sleep_watchdog": "passed", "local_interval_timer": "passed", "ping_gateway": "passed", "ping_routed": "passed",
            "dns": token + ".dp5.test", "ping_by_name": "passed",
            "http": "passed", "netcat": "passed", "telnet_client": "passed", "token": token,
            "upstream_events": events}, indent=2))
        print("DP5 GUEST OUTBOUND ROUTED USB IP DNS TCP PASS", flush=True)
        echo_log = out / "usb-echo-results.jsonl"
        with echo_log.open("w") as log:
            echo_client = subprocess.Popen(
                ["sudo", "ip", "netns", "exec", upstream, sys.executable, "-u",
                 str(Path(__file__).with_name("exqlem_echo_probe.py").resolve())],
                stdout=log, stderr=subprocess.STDOUT)
        try:
            showcase = run(*prefix, sys.executable, str(Path(__file__).resolve()),
                           "--showcase-probe", secrets.token_hex(3), timeout=200)
            (out / "usb-echo-guest-transcript.txt").write_text(showcase)
            assert "DP5 NATIVE C AND JAVA ECHO SERVERS PASS" in showcase
            assert echo_client.wait(timeout=20) == 0, echo_log.read_text()
        except Exception as exc:
            (out / "usb-echo-failure.txt").write_text(str(exc))
            raise
        results = [json.loads(line) for line in echo_log.read_text().splitlines()]
        assert [x["port"] for x in results] == [9090, 9091], results
        assert all(x["status"] == "passed" and x["local"] == "198.18.0.2"
                   and x["peer"] == GUEST_IP and x["bytes"] == 1543 for x in results), results
        (out / "usb-echo-verified.json").write_text(json.dumps({
            "native_source_compilation": True, "C": results[0], "Java": results[1],
            "transport": "routed USB CDC ECM TCP from upstream namespace"}, indent=2))
        print("DP5 ROUTED USB NATIVE SH4CC SH4JC ECHO PASS", flush=True)
    finally:
        if upstream_created:
            try:
                # The service is root-owned in the disposable namespace.
                for pid in run("sudo", "ip", "netns", "pids", upstream).split():
                    run("sudo", "kill", "-TERM", pid)
                if server is not None:
                    server.wait(timeout=5)
            except Exception as exc:
                print("upstream service cleanup:", exc, flush=True)
            try:
                run("sudo", "ip", "netns", "del", upstream)
            except Exception as exc:
                print("upstream netns cleanup:", exc, flush=True)
        if ns_created:
            try:
                run("sudo", "ip", "netns", "del", ns)
            except Exception as exc:
                print("netns cleanup:", exc, flush=True)
        if attached:
            try:
                # The runner is disposable. Detach the port for our busid only.
                status = wait_usbip_import(run, usbip, timeout=5)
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
    modes = parser.add_mutually_exclusive_group(required=True)
    modes.add_argument("--telnet-probe")
    modes.add_argument("--outbound-probe")
    modes.add_argument("--showcase-probe")
    args = parser.parse_args()
    telnet_probe(args.outbound_probe or args.telnet_probe or args.showcase_probe,
                 outbound=args.outbound_probe is not None,
                 showcase=args.showcase_probe is not None)
