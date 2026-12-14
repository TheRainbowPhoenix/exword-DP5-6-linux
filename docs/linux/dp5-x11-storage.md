# Eight-MiB storage-backed X11

All X11 builds now use either the 8 MiB hardware limit (default) or the
6 MiB stress profile. No embedded X11 or 14 MiB profile is built. The stock loader's physical staging limit is
unchanged; ExQlem still has a separate staging area outside Linux RAM.

```sh
BOARD=dp5 DP5_X11=1 DP5_X11_STORAGE=1 DP5_X11_RAM=8 \
  DP5_CMDLINE="console=ttyDP0 rdinit=/init dp5.x11=1 dp5.sd=1 dp5.apps=/dev/dp5sd1" \
  bash linux/build.sh kernel
```

For ExQlem add DP5_EXQLEM=1. The SD driver is experimental; do not install
the physical kernel until its staging size and board-specific SDHI
clock/pin configuration are verified.

## Boot and applications

The small static C /init mounts proc, devtmpfs, and the explicitly
selected FAT volume read-only, then execs file-backed BusyBox to run
/init-stage2. No BusyBox, TinyX or Xlib ELF is unpacked in RAM. The package
contains DP5X11/{BUSYBOX,CCSERVER,CCAPPS}.BIN and SHA256.TXT. It is generated
under the output directory's storage tree. Mount errors stop with an
explicit console message (reboot with a recovery kernel/card).

The new X11 root is depth 16, RGB565, 528x320, 337920 bytes. It is a patched
copy of the pinned TinyX source. CATWM and st convert palette entries
using actual visual masks. st caches displayed cells (including cursor
and selection); Expose and ConfigureNotify force complete redraw.
No duplicate terminal pixmaps. TinyX exposes fewer protocol extensions
and uses bounded client queues. These changes require real host and SH4
regression evidence; theoretical savings are not measured PSS.

## Storage

- `dp5.sd=1 dp5.apps=/dev/dp5sd1`: read-only SDHC/SDXC PIO via SDHI at
  0xa4cf0000, documented by [ExQlem's SD test](https://github.com/TheRainbowPhoenix/ExQlem/blob/062d0d01e5801755dcc090dcc93b2aa198ca5eee/exword/test/sd.c).
  Uses bounded polling and a serialized worker, no NAND or NOR writes.
  Requires working controller clocks/pins inherited from firmware.
  SDSC, hotplug, DMA and physical-board timings are not validated.
- `dp5.fugue=<verified NOR offset>,<128-KiB sectors> dp5.apps=/dev/dp5fugue`:
  existing read-only raw Fugue/FAT mapping, no default physical geometry.
- ExQlem-only `dp5.fugue_fixture=0x0cc00000,24`: optional synthetic Fugue
  test, not storage hardware. CI uses actual SDHI emulation and a disposable
  MBR SD image, while the host Fugue parser regression remains in place.

Neptune's host filesystem preserves Casio firmware RAM, MMU mappings and
state around file calls. This kernel destroys that state. Its drv0
corresponds to internal NAND via firmware FTL; ExQlem fsmirror hooks are
file APIs, not a Linux NAND block transport. The documented FLCTL/NAND
registers do not establish the on-device FTL layout or bad-block/ECC
management. Native NAND and persistent Fugue writes remain gated pending
verified hardware dumps/geometry and failure-safe writer tests. Do not
reuse ClassPad NOR offsets on DP5. No physical writes are enabled.

References: [Neptune stage1](https://github.com/TheRainbowPhoenix/NTOS_SH4/blob/neptune/boot/ntldr/exword/stage1.c),
[Neptune Fugue](https://github.com/TheRainbowPhoenix/NTOS_SH4/blob/neptune/drivers/fugue.c),
[ClassPad reader](https://github.com/KaraRyougi/wince-classpad/blob/main/bsp/classpad50/SRC/INC/classpad_fugue.h),
[ClassPad writer](https://github.com/KaraRyougi/wince-classpad/blob/main/bsp/classpad50/SRC/INC/classpad_fuguewr.h),
[ExQlem file mirror](https://github.com/TheRainbowPhoenix/ExQlem/blob/062d0d01e5801755dcc090dcc93b2aa198ca5eee/exword/docs/fsmirror.md).

## CI

Prior eight-MiB synthetic Fugue boot succeeded with 4720 KiB early available,
1320-byte map, and an interactive BusyBox shell. Both old desktop runs
timed out at a fixed-pixel screenshot check, not a proven OOM. New CI
requires a real RGB565 XQueryTree/focus geometry check, actual screenshots,
vi save and client PSS; console startup stages and logs are retained on
failure. SDHI test uses an MBR card image, not extra RAM backing the apps.

## Six-MiB stress target

Set `DP5_X11_RAM=6` for the same workload with two MiB excluded from
Linux. The console framebuffer and DMA area move from 0x0c7a0000 to
0x0c5a0000. CI validates kernel end, guest RAM configuration and no swap,
and collects both runs independently. No claim of desktop fit until the
real guest X11/vi tests pass. ExQlem's compressed staging area is separate;
physical loader layout must still be checked in a non-ExQlem build.

The default fixed X11 font now contains the existing Latin-1 subset only,
reducing its 65536-slot encoding table to 256 slots, with the original
6x13 glyphs and cursor retained. Full Unicode fixed-font coverage is
intentionally unavailable in this low-memory profile. The host geometry
probe checks the root format and fixed font bounds. Core XID masks, client slot count and resource hash sizes remain upstream
compatible; the embedding still limits simultaneously connected peers. Kernel features not required
for this workload (SysV IPC, swap, GPT, block schedulers) are disabled.
CI requests a 16 KiB coherent pool rather than 128 KiB; the boot log is
needed to verify the effective allocation.

CI #49265170271 detected a native SDHC card and dp5sd1 but failed to find
BUSYBOX.BIN after mounting. The retained FAT12 image independently contains
all three files with byte-for-byte correct data. The new standard FAT16
fixture has a correct MBR and hidden-sector count; ExQlem SD is explicitly
read-only, and init prints raw VBR/root/package sector fingerprints and
mounted directory names. CI extracts all package files from the partition
and compares them before boot. Fail fast on storage-init failure. The
actual cause of the earlier lookup failure is not established yet.

Both native physical kernels are now built and checked against the real
loader's compressed image/stub/heap staging layout, separately from the
ExQlem boot. This is a build-time layout check, not a physical boot test.

## Supervisor regression (CI 49279949590)

Both 6 and 8 MiB builds passed SD sector checks, mounted BusyBox, interactive
shell and physical-loader staging validation. The host X11/vi regression
also passed. Guest startx failed before any client because the generated
BusyBox configuration disabled CONFIG_KILL and CONFIG_ASH_JOB_CONTROL;
/bin/kill did not exist. The script silently redirected its failed kill -0
check and reported a false server exit. CONFIG_KILL is now mandatory and
/bin/kill points to the file-backed BusyBox. Both early userspace and
startx execute a real signal-0 check against their own PID. A subsequent
process exit includes its wait status and startup-stage diagnostics; CI
captures those lines before treating the session as failed. This fixes a
supervision defect, not proof of a working guest X11 session or 6 MiB fit.

CI #49297248884 confirmed the kill applet was present but both supervisor
preflight commands accidentally contained a single literal dollar sign
instead of the shell PID expansion. Corrected both scripts; host tests now
execute the actual shipped checks and check a real child's exit status.
No RAM or storage configuration changes are required for this fix.

## Compact console and 6 MiB interaction

CI 49299780427: 8 MiB passed real CATWM/st/vi file save and console restore;
6 MiB reached desktop and reported 232 KiB MemAvailable but the keyboard
screenshot was unchanged. The stopped CPU was servicing SD PIO; this is
consistent with paging delay, not definitive proof of a missed key.
The storage kernel now reserves one 4 KiB text cell page instead of 332 KiB
of RGB565 console pixels (328 KiB recovered on 4 KiB pages). The physical
console address stays unchanged; the existing 8-line DMA buffer is shared
under the LCD ownership lock. Non-storage kernels retain the old console.
QMP reads the versioned DP5TEXT1 character buffer and still independently
checks the actual LCD screenshots. The 6 MiB test holds keys longer and
waits for visible damage without retrying toggle keys or relaxing file proof.
Hardware timings, actual reclaimed memory and full 6 MiB session remain to
be measured in the new CI run. No additional frame buffer or swap is used.

A 40-bit dirty-row bitmap avoids rasterising all 40 rows on ordinary console
writes. Scrolling and graphics release invalidate the full text screen;
failed DMA leaves the affected row pending for the next refresh.

## dp5-lowmem: experimental 4 MiB branch

The known-good 6/8 MiB branch remains at 12e8ee2928fe9b45ac1543aee5496fc9ac64583b. The low-memory branch
pins TheRainbowPhoenix/tinyx-exword c908324d13e0331c8148cfeb9c3eb6e5eb6ec380; the RGB565 backend,
font subset and resource table changes live in that fork. Its fixed and
cursor fonts are the only built-in fonts, and its core resource allocator
supports 16 slots and 16-bucket initial hash tables. The embedder starts
with 1 KiB I/O buffers and smaller client queues. CI builds 4, 6 and 8 MiB
independently. The 4 MiB profile additionally requests small kernel tables,
ramfs rather than tmpfs, no sysfs or network filesystems and madvise support.
These are experimental changes: no 4 MiB boot or desktop has been verified.

The native SD driver now sends CMD18/CMD25 for multi-sector bvecs, CMD17/CMD24
for singles, CMD12 for multi-transfer completion, and CMD13 after writes.
Only dp5.sdwrite=1 plus the controller's non-write-protected status enables
writes. SDSC uses the CSD v1 capacity formula and CMD16, byte addressing;
SDHC uses CSD v2 and sector addressing. An allocation-free bio queue and
one 512-byte worker bounce buffer avoid per-request GFP_ATOMIC failures.
Physical controller programming timings and SDSC remain unvalidated.

## Separate writable FAT data partition

Keep /apps mounted read-only. Add dp5.sdwrite=1 and dp5.data=/dev/dp5sd2
only for an intentionally writable card. Run sddata to mount /data (rw,
nodev,nosuid,noexec); sync and umount /data before removing the card.
CI uses an additional disposable FAT partition, writes 8 KiB plus a text
marker, syncs, unmounts and remounts read-only, and then checks the exact
backing-image file contents after QEMU quits. App package hashes must not
change. Physical builds do NOT enable SD writes by default. No NAND/NOR
write paths are enabled. The physical clock/pin and SDSC compatibility
still need real-device testing; SD write persistence is not yet a passed
CI result until the new run succeeds.

The 4 MiB profile now pins TinyX 294bc96ea5e377962c0efd2646cb5aa291a49ad8 and selects an 8-bit RGB332
TrueColor root (528x320, 168960 bytes), saving 165 KiB relative to RGB565.
The Azur fragment shader expands RGB332 to the physical RGB565 panel;
6 and 8 MiB retain native RGB565. Both CATWM/st use actual visual masks.
The host tests require both root formats and real X11/vi behavior; the
4 MiB guest must still demonstrate the entire session, with no swap.

## CI 49310660004 recovery

The 6/8 MiB images reached BusyBox and matched BPB + DP5X11 sector
fingerprints, but stock firmware created an empty CASIO directory on the
writable card. The retained 6 MiB image differed in exactly four sectors:
both FAT copies, root, and directory cluster. CI pre-creates CASIO, retains
the exact fingerprint checks, and requires all sectors outside /data to
remain unchanged.

The 4 MiB image panicked before userspace. A local ExQlem replay of the
exact CI artifact and the printk text ring resolved the stack trace to
copy_process -> kernel_clone -> kernel_thread -> kthreadd.
Managed zone was 1724 KiB, kernel stacks 120 KiB, unreclaimable slab
556 KiB, buddy free 104 KiB, PCP free 204 KiB, min watermark 164 KiB.
The 4 MiB profile tries SH 4 KiB stacks with scheduler corruption checks
and stack usage diagnostics, a 64 KiB allocator minimum, a bounded PCP
fraction (64), no ethtool netlink/GPT/POSIX interval timers. The 6/8 MiB
profiles retain their default allocator and stack policies. These are
experimental choices, not a proven 4 MiB boot or desktop. The 4 MiB
physical kernel must not be used until stack-depth and storage tests pass.
CI now fails immediately on a kernel panic instead of waiting 360 seconds.

A local replay with the pre-seeded card verified all three fingerprints
and native CMD18 reads. The existing BusyBox forwarded noexec to VFAT
because CONFIG_FEATURE_MOUNT_FLAGS was disabled. Enable and assert the
option rather than weakening /data's nodev/nosuid/noexec protections.
CI also records the 4 KiB printk text ring and resolves stack addresses
from the exact System.map; persistence failures have an explicit marker.

## Networking priority and 4 MiB second recovery

CI 49321626137 passed all 6/8 MiB offline X11 and persistent SD tests.
4 MiB now reached dp5_sd_init -> add_disk -> disk_scan_partitions ->
msdos_partition -> read_part_sector; its free pages were exhausted before
free_initmem(). For lowram, register only a privileged misc control node
during initcalls; PID 1 opens it after init memory is released and registers
the real block disk. USB ECM device registration is deferred similarly.

4 MiB defaults to DP5_USB_NET=1 (IPv4, TCP/UDP, UNIX, POSIX timers retained).
DP5_USB_NET=0 is an isolated diagnostic comparison, not the target.
Omit forced SuperH perf events only on this profile; use 4 KiB rather than
256 KiB for the source port perturbation table (order 10). Randomization
remains but smaller state is a security/performance tradeoff. Disable
optional inet diagnostics/IPv6, not core IP. USB FIFO setup remains
unvalidated on physical hardware and requires dp5.usbnet=1 explicitly.
On storage builds no network daemon is started by default. usbnet link
brings up usb0, usbnet client configures gateway and DNS. CI validates
real USB descriptors and Linux host cdc_ether, ping and HTTP nonce, then
stops its temporary HTTP server and pings again while X11 is active.
6 MiB network is a fallback comparison; 6/8 MiB offline remain regressions.
Neither the new 4 MiB network target nor physical USB is yet verified.

The previous 4 MiB config also compressed the inner initramfs with XZ:
Linux 6.18.65 scripts/Makefile.lib uses --lzma2=dict=1MiB and the
streaming initramfs decoder uses XZ_DYNALLOC. Its asynchronous unpack
can overlap device initialization; a 1 MiB working dictionary is far
too large here. Use uncompressed built-in cpio with no RD_XZ and
initramfs_async=0 for lowram, keeping the outer kernel zImage XZ.
This removes the potential second 1 MiB decoder allocation, at the
cost of a slightly larger expanded init section. Actual savings and
the networked 4 MiB desktop remain to be measured.

A diagnostic replay of CI 49321626137's *unchanged* 4 MiB offline kernel
except for an inner XZ block dictionary header (1 MiB -> 128 KiB, header CRC
recomputed, decompressed cpio identical, outer zImage length unchanged)
booted to BusyBox with MemTotal=1932 KiB and MemAvailable=440 KiB; the
full X11 session did not finish. This demonstrates the boot-time dictionary
problem independently of the uncompressed-initramfs source changes.
The first no-perf build found SH's UBC capability is tied to perf; lowram
must disable HAVE_HW_BREAKPOINT and report arch_has_single_step() false
instead of compiling the perf-dependent ptrace single-step functions.
Normal ptrace remains, hardware single-step is not available in lowram.
6 MiB network CI booted and passed the SD write test; its USB host helpers
are extracted to artifacts/exqlem-usb-tools (not the older exqlem-src path).
Its physical compressed kernel (1,335,328 bytes) exceeds the existing
loader staging check; no loader safety boundary is relaxed.

CI 49334342011 compiled both 4 MiB configurations but failed the final
link: debugtraps.S and cpu/sh3/ex.S unconditionally reference
breakpoint_trap_handler, previously supplied by perf-dependent
hw_breakpoint.o. Supply a fallback in always-built traps.c only when
HAVE_HW_BREAKPOINT is disabled. Preserve the existing die notifier,
deliver SIGTRAP for unhandled user traps, and report unhandled kernel
traps as fatal instead of returning to a faulting instruction. Do not
rewind the PC as for software TRAPA, since the UBC vector uses the same
handler. Full profiles retain the original hardware breakpoint handler.
This fixes the identified missing symbol without restoring perf or
removing IPv4; full native linking and boot remain CI validation gates.

## CI 49336255186 recovery

Both 4 MiB kernels linked and reached BusyBox. The offline guest passed
persistent writes and brought up native RGB332 TinyX, but CATWM died
with SIGSEGV (139), MemAvailable=140 KiB. The 4 MiB network guest was
stopped by a missed BPB log line: the other two sector hashes matched
exactly, but the 40-row console scrolled before the first sample.
Stage 1 now saves actual raw-sector hashes and mounted BusyBox size to
a small boot proof; CI explicitly queries sdprobe at the shell, requiring
all three exact hashes. Host persistence verification is gated on the
guest write test actually running and passing; a boot failure still fails
the job. The 6 MiB network guest passed ICMP/HTTP and SD, then its server
died with status 132 during client startup. This is not a demonstrated
OOM kill (which would return 137). Use the same lean kernel on 6 MiB net,
disable unused PTP and core dumps, limit speculative SD readahead to four
pages, and preserve TCP/UDP and the real full desktop test. The 6/8 MiB
offline baseline profiles remain unchanged except for the proof query.

Lean X11 startup now replaces the console shell with startx in CI and
execs vi in its PTY child, eliminating two resident shell instances.
The same native CATWM/two-st geometry, input and exact vi file proof are
still required. The supervisor checks vi's completed file and child
status after the session. All storage kernels log user SIGSEGV, SIGILL
and page-fault OOM with PC/PR/address; retain unstripped application
symbol maps for further debugging. CATWM logs startup stages and guards
failed keyboard-map allocation; integer tile ratio avoids SH soft float.

A local ExQlem GDB-stub replay of the exact 4 MiB CI artifact reproduced
CATWM SIGSEGV at PC 0x432024 (shared CCAPPS ELF), fault address 0x1c,
r10=0. The surrounding native code calls SH getpeername/getsockname
(syscalls 346/345), identifying libxcb's credential discovery path.
This is not a kernel OOM kill. The target Xlib now supplies explicit
empty authorization only for the owner-only local :0 Unix socket and
XAUTHORITY=/dev/null with DP5_X11_LOCAL_NOAUTH=1. Remote displays and
explicit XSetAuthorization continue using normal authentication.
Also guard Xlib cleanup after a failed private connection allocation,
use 2 KiB Xlib output buffers and request smaller libxcb queues when
supported by its configure, and retain native nm maps before stripping.
This avoids the observed failing path; it is not proof of the underlying
register/pointer failure or of a full 4 MiB desktop.

## CI 49344125103 recovery

6 MiB with USB and 8 MiB offline completed the full test, including
persistent SD; 6 MiB USB had 412 KiB MemAvailable at desktop, TinyX PSS
928 KiB, and real ICMP while X11 was active. 6 MiB offline failed only
the idle comparison: its retained desktop and idle images differ in the
16x16 mouse cursor at [257,153,273,169]. Require a bounded quiet window
after initial paint, then an unchanged LCD during the idle test.

4 MiB network passed all SD checks, USB enumeration, ping and HTTP nonce
but its CGI child faulted (pc=60921f09, pr=0040f482) and emitted empty
machine=. A small file-backed native CGI calls uname() and streams
/proc/net/dev itself, instead of spawning ash/uname/cat. The same
nonce, live machine string and USB counters remain required.

4 MiB offline reached CATWM READY but xprobe received SIGILL at 00433d84
(actual ELF opcode 6186, a valid MOV.L instruction) and startx later
SIGSEGV at d001402b. This is not a demonstrated OOM kill; the instruction
and return addresses suggest corruption under pressure. For 4 MiB only,
reuse CATWM's existing X connection for the same real root/font, window
geometry and focus queries, with atomic proof publication; retain
independent xprobe on 6/8 MiB and normal host tests. Source the memory
report instead of creating another shell. Neither change establishes
the underlying cause of invalid execution or proves a full 4 MiB fit.

## Opt-in 4 MiB linker GC and SD swap experiments

The normal 4/6/8 MiB jobs retain their existing settings, including
SwapTotal=0. The independent 4MiB-offline-gc and 4MiB-net-gc jobs set
DP5_KERNEL_GC=1, selecting CONFIG_LD_DEAD_CODE_DATA_ELIMINATION after
retaining the SH zero page and machine-vector linker sections. Build checks
verify the configuration and entry/vector layout; kernel-size.json reports
expanded and resident-image estimates (not compressed zImage sizes).
This is an experimental SH port, not an upstream-supported LTO configuration.
No -flto is forced into the SH/GCC kernel build.

4MiB-net-swap independently sets DP5_SWAP=1 and CONFIG_SWAP=y, with no
zswap. CI creates a disposable 16 MiB big-endian 4096-byte-page swap v1
partition (MBR type 0x82, /dev/dp5sd3), separate from the read-only apps
and writable data volumes. Stage 1 calls swapon only with explicit
dp5.swap=/dev/dp5sd3, dp5.sdwrite=1, dp5.apps=/dev/dp5sd1 and
dp5.data=/dev/dp5sd2. No guest-side formatting or auto-selection.
The physical build does not enable swap at boot without those parameters.
The CI test still requires real USB networking, CATWM/two st windows,
geometry, editing, exact saved file and RAM budget evidence; only the
explicit swap profile expects 16380 KiB of active swap, and records
the actual device and usage. Host SD verification allows writes only
inside the data and swap payload extents, preserving apps, MBR and swap
header. SD swap is slower and increases write wear; use a disposable
or dedicated card and back up data before any physical experiment.

Full SH build, boot, memory savings and swap I/O are CI validation gates,
not yet established results. Slab allocation tuning remains separate.

## CI 49376000152: 5 MiB intermediate profiles

Linker GC succeeded: resident image size fell from 1816696 to 1463896
bytes offline (344.5 KiB) and from 2166536 to 1817800 bytes with IPv4
(340.6 KiB). Guest MemTotal increased from 1992 to 2336 KiB offline
and 1652 to 1992 KiB with networking. Both GC guests still reported a
real OOM kill during X11 startup. The independent SD swap experiment
compiled (2191304 resident bytes, +24.2 KiB vs no-GC network baseline);
its runtime result was pending when this change was prepared.

Add 5MiB-offline-gc and 5MiB-net-gc with CONFIG_MEMORY_SIZE=0x00500000,
lean configuration, RGB332, inline geometry probe and zero swap. Keep all
4/6/8 MiB controls unchanged. The reserved console/graphics address
is computed from the configured RAM end (0x0c4a0000 for 5 MiB); the
existing loader staging/expanded-image overlap guards still apply.
The existing 4 MiB-only allocator reserve and emulator ITLB workaround
are not extended to 5 MiB. Full boot and real desktop/USB/editing evidence
are required; an additional MiB is not a guarantee of success.
