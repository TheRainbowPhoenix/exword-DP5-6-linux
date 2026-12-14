# Experimental DP5 USB Ethernet on ExQlem

The existing 8 MiB DP5 kernel had neither NET nor USB enabled. This
emulator-only profile (DP5_EXQLEM=1 DP5_USB_NET=1) enables Linux IPv4 and
implements a small high-speed CDC ECM function directly on the SH7305
USB controller at 0xa4d80000. It polls the function FIFOs at HZ=100;
no USB host controller, generic UDC framework, or imaginary IRQ is used.
Physical hardware timing, clocks, USB reset behavior and full-speed
operation still need validation. The VID/PID is for emulator testing.

The enlarged kernel uses an LCD framebuffer at 0x0cf00000 (P2 0xacf00000),
outside the lower 8 MiB managed by Linux and the loader staging area.
The stock loader and non-network profiles keep their original framebuffer.

With dp5.usbnet=1, /init configures usb0 as 192.168.77.2/24 and starts
BusyBox httpd on that address port 8080. Otherwise run usbnet start
manually. No gateway or forwarding is configured by the local-only start command. The HTTP CGI echoes
a nonce and real kernel architecture and network counters; it executes
no client-supplied commands. nc is available. For intentional local
debugging on a trusted USB cable, usbnet telnet starts a plaintext,
unauthenticated root shell on port 2323. It is not started by default. CI explicitly types the local command
only after isolating its USB interface in a private network namespace. Do not expose it to other networks. SSH is not included.

CI boots the actual installed add-in from stock Library, requires the
existing C, Java and keyboard tests, then connects the QEMU USB chardev.
It reads live descriptors, starts the pinned ExQlem USB/IP bridge,
attaches through native Linux vhci_hcd and requires a newly created
cdc_ether interface. It moves only this interface into a private
network namespace, sets 192.168.77.1/24, pings the guest, and curls
a guest CGI with a fresh random nonce. A successful response must contain
the nonce, uname machine and usb0 counters. Then CI types usbnet telnet
using the emulated keyboard, connects over the same USB IP link, runs
a randomized arithmetic echo and uname, and requires their actual
output. No remote shell is enabled until that explicit local action.
No QEMU network backend,
TCP forwarding, or host server is used. Evidence is retained on failure.

For manual Linux hosts with CDC ECM support, configure the new USB
interface with 192.168.77.1/24, then curl http://192.168.77.2:8080/cgi-bin/probe?hello.
No DHCP, IPv6 or SSH yet. The driver is deliberately scoped to the
emulated controller's FIFO semantics, not a fully generic USB gadget.

The first successful networking build (run 49202485009) boots the stock
add-in, preserves all C/Java tests, enumerates CDC ECM and binds the real
runner vhci/cdc_ether interfaces. Its original host test raced udev's
usb0 -> enx name change. The harness now matches driver/MAC/ifindex and
moves the settled interface into the isolated namespace with a stable name.
ICMP tests cover 56, 470 and 1200 bytes of payload: the 470-byte case
crosses the exact 512-byte Ethernet/USB packet boundary (including host
padding and guest ZLP); 1200 bytes requires multiple USB packets.

## Outbound client / host connection sharing

CDC ECM is bidirectional already; PPP would add a second protocol without
benefit. The guest now has ifconfig, ip addr/link/route, route, ping,
nslookup, telnet, nc, wget (plain HTTP) and netstat. Enable outbound
networking explicitly with `usbnet client [DNS_IP]`: it sets the static
192.168.77.2/24 address, default route via 192.168.77.1 and /etc/resolv.conf.
DNS defaults to the host's USB address. The host must actually provide a
resolver and route/NAT; no Internet access is assumed.

On a Linux host using NetworkManager, choose the actual USB interface name:

    sudo nmcli con add type ethernet ifname enx020000007701 con-name dp5-share ipv4.method shared ipv4.addresses 192.168.77.1/24 ipv6.method disabled
    sudo nmcli con up dp5-share

NetworkManager shared mode configures host-side IPv4 forwarding, NAT and a
local DNS forwarder (subject to host firewall/network policy). It is an
optional manual configuration, not part of CI. On the EX-word:

    usbnet client
    ifconfig usb0
    ip addr
    ip route
    ping -c 3 192.168.77.1
    nslookup example.org
    ping -c 3 example.org
    wget -O - http://HOST_OR_TEST_SERVER:8081/
    telnet HOST_OR_TEST_SERVER 2324

Only use plaintext telnet with trusted test services. Do not start the
unauthenticated guest telnetd when sharing a real LAN. The guest's HTTP
client does not provide verified HTTPS. A host without NetworkManager
needs an equivalent IPv4 forwarding/NAT and DNS configuration.

CI preserves the green inbound ping/HTTP/telnet test, then constructs a
second namespace connected to the USB router through a veth pair.
192.168.77.1 forwards traffic to 198.18.0.0/24; a separate Ethernet
endpoint 198.18.0.2 serves a nonce-specific DNS A record, HTTP resource
and TCP challenge. The guest commands run via the already proven
remote shell and require gateway ping, routed ping, nslookup using
resolv.conf, ping by hostname, wget, nc and an actual outbound BusyBox telnet client. The upstream server logs
must independently identify the real 192.168.77.2 source and random
token. No host proxy, public Internet, NAT or QEMU netdev is used in
CI. Routing is enabled only in the temporary router namespace; both
namespaces and their services are cleaned up. This tests L3 forwarding,
not Internet reachability or physical-device compatibility.

Run 49206341114 reached the first guest-originated gateway echo reply,
then stalled. The final PC 0x8c00516c resolves inside default_idle
(0x8c005154), and the bridge recorded long gaps in USB traffic. The
emulator network profile initially tried generic IRQ-enabled polling
idle instead of SuperH SLEEP. Run 49207985954 reproduced the identical
stall even with polling idle. The actual failed kernel config shows
CONFIG_POSIX_TIMERS disabled, and System.map resolves sys_alarm and
sys_setitimer to the weak sys_ni_syscall ENOSYS stub. BusyBox fancy
ping sends one packet then schedules subsequent sends using ITIMER_REAL.
This explains the stall without requiring a USB or idle defect.
Enable CONFIG_POSIX_TIMERS in the USB networking fragment, restore the
normal SH idle path, assert real timer syscall implementations at build
time and require a two-packet loopback ping before any outbound USB test.
The test still requires all original network operations, a zero guest
exit status and a complete transcript.

## Native network programming showcase

The Linux SH4CC runtime now provides direct Linux/SH socket syscalls
(socket, bind, listen, accept, connect, shutdown) and small sys/socket.h
and netinet/in.h headers. Existing read/write/close operate on sockets.
These are raw negative errno results, not full POSIX libc wrappers.
The SH4JVM already has a Linux POSIX java.net backend; the example
uses its ServerSocket, Socket, InputStream and OutputStream classes.

    cc /examples/echo-server.c -o /tmp/echo-server
    /tmp/echo-server

    sh4jc -d /tmp /examples/EchoServer.java
    sh4jvm -Xmx524288 -cp /tmp EchoServer 192.168.77.2

The servers bind to the USB address, listen on 9090 and 9091 respectively,
echo binary data until peer EOF and then exit. They are opt-in, not
enabled at boot. From a configured trusted host, run e.g.
`printf 'hello\\n' | nc 192.168.77.2 9090`. Restart each server for a
second connection.

CI invokes /bin/usb-echo-test through the verified guest shell after the
outbound routing checks. The guest compiles both source files from
scratch and runs the resulting ELF/class in sequence. The upstream
namespace connects over the routed USB link, sends a new 1543-byte
binary payload to each, half-closes TCP, and compares every echoed
byte and records the payload hash. Both guest process exit statuses
and compiler/server markers are mandatory. The host Java port also
gets a real loopback socket test during the build. No compiled echo
ELF or class is bundled in the guest.

The fixed POSIX-timer kernel (run 49209181587) passes local ExQlem
two-packet loopback and guest-originated USB gateway ping, with 0% loss.
CI then exposed a second missing ABI: CONFIG_COMPAT_32BIT_TIME was
disabled, making sys_nanosleep_time32 a weak ENOSYS stub. Musl's short
sleep path on SH calls the old nanosleep syscall, and BusyBox timeout
uses sleep(1) without checking its return value. Consequently the
watchdog loop can expire immediately. Enable CONFIG_COMPAT_32BIT_TIME,
assert a real time32 nanosleep symbol and require timeout 15 sleep 2
to advance guest uptime by at least two seconds before the network
checks. Retain all original watchdogs and independent host deadlines.
