# External SNTP on DP5 Linux

No kernel module or boot-time daemon is required. Copy the static SH4A
no-FPU binary from the sntpd-linux-sh4 CI artifact to the SD applications
partition: DP5X11/SNTPD.BIN. It is loaded on demand, and exits when done.

```sh
/apps/dp5x11/sntpd.bin --clock
/apps/dp5x11/sntpd.bin --query 192.168.77.1
/apps/dp5x11/sntpd.bin --once 192.168.77.1
```

Use a trusted NTP server, numeric address if DNS is not configured.
The USB Ethernet host can run tools/sntp_gateway.py on its guest-facing
interface (UDP 123). For an upstream NTP relay, e.g.:

```sh
sudo python3 tools/sntp_gateway.py --bind 192.168.77.1 --upstream time.nist.gov
```

The relay needs working outbound UDP 123 and DNS on the host. It does
not fall back to local time if upstream fails. Alternatively use a real
NTP server such as chronyd on the host with access restricted to the
EX-word USB subnet. SNTP is unauthenticated. Do not expose the fixture
to the public Internet. The default gateway mode returns the host's
wall clock; it does not claim to be NIST synchronized.

The independent external workflow reuses the known 8 MiB CI kernel,
adds the binary to a disposable SD image, deliberately seeds the guest
clock to 2000, then queries the host clock over native USB Ethernet.
It captures the real LCD (including a separate MicroQuickJS clock)
and independently validates the actual guest readback and matching
host UDP response. No change to the regular RAM matrix or kernel config.
