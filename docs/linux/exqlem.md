# ExQlem experimental DP5/6 Linux build

The normal upstream DP5 loader remains restricted to the known XD-A4850 firmware.
The separate ExQlem build deliberately does not whitelist firmware/model/CPU
identities; it uses the active add-in dispatcher at `0x74000000`. It is only
intended for disposable emulation. Do not install the ExQlem build on hardware.

Neptune's EX-word loader uses a firmware-facing bounce buffer and a separate
high RAM arena on A8500. ExQlem currently exposes 16 MiB of RAM starting at
physical 0x0c000000. The experimental DP5 compressed image is linked/staged
at physical 0x0c800000 (P1 0x8c800000), its uncached stub at 0x0c9ff000.
The Linux kernel still manages the original lower 8 MiB. The visible
`CONFIG_SH_DP5_EXQLEM` board option selects the compressed link offset and
the SH7305 DSP/no-FPU profile despite the emulator's SH7785 CPU core ID.
The existing
position-independent P2 stub masks interrupts, purges caches, stops the
timers/DMA, disables and invalidates the MMU, and jumps to the compressed
kernel. These addresses are emulator assumptions, not a proof of compatibility
with every real or emulated device.

CI downloads the user-maintained ExQlem testing release and the same SHA-256
pinned fixture as ExQlem's stock USB E2E. It installs the generated package
directly into a temporary mirror overlay in the format of libexword-re:
encrypted CRLF HTM files under DRV0/DP5LP/_CONTENT, _USER, and a 180-byte
registry record. It never writes the fixture or distributes firmware.

The mandatory boot test enters the real stock Library, selects DP5LP and launches
it. It does NOT use -kernel, change the CPU PC, inject kernel memory, or treat a
loader jump as success. Exact glyph decoding of the physical RGB565 console
requires the marker from BusyBox /init and a shell prompt. It sends a real
keyboard command through QMP and requires its output as a separate line.
Screenshots, console text, register dump and QEMU logs are retained on failure.

The test covers the pinned CY101 XD-A8500 fixture first. Other ROMs need their
own fixture and navigation/ABI validation. Skipping model checks alone does
not establish that their peripherals, keyboard or memory layout work.

The add-in and diagnostic payload are compiled in the pinned Hollyhock 3
v2.2.2 container using its CP-dockercross `sh4a_nofpueb-elf` GCC, not the
Ubuntu Linux-targeted compiler. The script records the compiler version
and target, rejects GCC older than 14 and validates the ELF byte order.
No SDK startup, libraries or Linux ABI are linked into the add-in.
The kernel and BusyBox retain the upstream big-endian Linux/musl toolchain.

A parallel **Stock add-in loader handoff (not Linux)** job builds a tiny
separate diagnostic payload with the same D01. It verifies the complete
payload bytes at physical 0x0c800000 and guest-written SR/MMUCR/CCR after
entry. This makes failures in packaging, UI or MMU handoff visible without
waiting for a full Buildroot build. It never counts as a Linux boot.
The toolchain cache is saved immediately after successful creation.

Both emulator jobs use the shared fetch-exqlem action to pull
`ghcr.io/therainbowphoenix/exqlem:latest` (built from ExQlem's main branch).
Set the Actions variable `EXQLEM_IMAGE` to a commit tag or a digest-qualified
reference in the same GHCR package to pin the emulator. The Linux boot job
extends the exact registry digest with `.github/docker/dp5-exqlem.Dockerfile`
and caches the entire derived image by base digest and Dockerfile SHA-256.
Cache hits load the saved image rather than rebuilding it. The handoff-only
job can use the unmodified base image.

The base image must include the revision-matched USB/IP helpers at
`/usr/share/exqlem/usb-tools/`. The full Linux job checks those files and
imports before building the derived image. Rolling tags (`latest`, `testing`)
are retried for at most 15 minutes while an upstream image is publishing;
explicit digest or commit pins fail immediately if incompatible. The derived image validates and exports them
to the runner with docker cp; no ExQlem source checkout or cross-repository
token is required. The OCI source revision is checked on cache hits and
misses. No emulator ZIP or host QEMU libraries are needed.
The stock fixture remains independently SHA-256 verified.

The Python/QMP harness and kernel build remain on the Ubuntu runner;
only QEMU executes in Docker. Bind mounts retain identical absolute paths
for the fixture, QMP socket, NAND/overlay and evidence, and host networking
lets the existing USB/IP bridge reach the emulator without privileged
containers. Local native runs may still use `--qemu` and `--plugin`.
The full boot job uploads built images before pulling the container so a
registry error cannot hide the build products.

Run #4 proved the real stock Library add-in reaches Linux 6.18.65 and a
BusyBox shell. Its automated assertion failed because the minimal BusyBox
had neither the ash test builtin nor the bracket applet enabled. The init
self-check now verifies real `uname -s`, `uname -m` and an executable shell.
The emulator-specific kernel reports `sh4a_nofpueb` through UTS (not a
compiler triple); it still uses the existing SH7305 DSP/no-FPU profile and
Linux/musl ABI. The bare-metal compiler remains `sh4a_nofpueb-elf` and the
Linux compiler remains `sh4aeb-buildroot-linux-musl`. CI requires the real
userspace marker, machine name, and a shell prompt, then types and verifies
a command. The boot milestone is saved separately even if keyboard testing
fails. The installable DP5LP directory and raw/compressed Linux images,
ELF, configuration, and symbols are uploaded before QEMU, independent of
its exit status. These emulator packages must not be used on hardware.

## Native C compilation inside DP5 Linux

The Neptune C compiler and linker are vendored at the exact source commit
1477c90611f70b4c6e8983b5854feb90c1706472; no GitHub checkout/API is needed during the build.
They are cross-built as static SH4A big-endian Linux/musl executables and
embedded in the ExQlem initramfs. The linker's new `-f linux` target emits
native user-space ET_EXEC ELF with separate RX/RW segments and EF_SH4A_NOFPU.
The small freestanding runtime implements Linux write/exit syscalls, puts,
putchar and a limited printf (literal text, %s, %c, %d, %%).

    cc /examples/hello.c -o /tmp/hello
    /tmp/hello
    echo $?

Expected output: Hello from sh4cc 42; exit status 42. The image contains
source, the compiler, the linker and a runtime object, but no precompiled
hello executable. In CI /init runs the same native compile/link/execute
sequence before opening the interactive shell. The QEMU harness requires
both output and an explicit success marker, then tests keyboard input.
This is a small C compiler, not GCC or a full Linux libc/sysroot.

## Native Neptune Java compiler and VM

The emulator image also includes SH4JC and SH4JVM from Neptune commit
1477c90611f70b4c6e8983b5854feb90c1706472. The build checks out this exact revision, changes the
upstream Linux/SH OS detection to use POSIX rather than Neptune calls, and
cross-links the compiler and interpreter into one static no-FPU Linux ELF
(to avoid carrying two copies of the VM). `sh4jc`/`javac` and
`sh4jvm`/`java` are aliases for that executable; the upstream class files
are packed into /lib/sh4java/RT.PAK, with the original license.

    sh4jc -d /tmp /examples/Hello.java
    sh4jvm -Xmx524288 -cp /tmp Hello

CI builds and runs a host regression before cross-building, then requires
native guest compilation of Hello.java and execution of the resulting
class. No precompiled Hello.class is installed in the guest. The example
prints Hello from SH4JC 42. The Java compiler supports the upstream Java
source subset; the VM interprets class files, not hardware BTU. The
full class library is supplied, but Linux kernel services (networking etc.)
remain limited and are not claimed to work. A kernel end check prevents
an expanded image from overwriting the existing LCD framebuffer.
