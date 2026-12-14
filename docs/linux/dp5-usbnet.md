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
manually. No gateway or forwarding is configured. The HTTP CGI echoes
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
