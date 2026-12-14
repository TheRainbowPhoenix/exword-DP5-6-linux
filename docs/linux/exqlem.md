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
