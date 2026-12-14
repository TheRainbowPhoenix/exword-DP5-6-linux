# Eight-MiB X11 storage profile (experimental)

The normal embedded X11 build remains available. The storage profile is
opt-in and keeps the two large static ELFs out of initramfs. FAT file-backed
text can be reclaimed and faulted back in; private writable pages and the
server framebuffer still use RAM. The package is flat, DOS 8.3 compatible,
and requires no writable system filesystem.

Build after preparing the normal SH4A big-endian musl toolchain and pinned
X11 sources:

```sh
BOARD=dp5 DP5_X11=1 DP5_X11_STORAGE=1 DP5_X11_RAM=8 \
  DP5_CMDLINE="console=ttyDP0 rdinit=/init dp5.x11=1 dp5.apps=/dev/dp5fugue" \
  bash linux/build.sh kernel
```

For ExQlem add DP5_EXQLEM=1; do not enable DP5_USB_NET unless required.
The experimental profile places console VRAM at physical 0x0c7a0000 and
reserves the DMA scratch immediately after it, inside eight MiB. The
physical loader's original staging limit and firmware gate are unchanged.
A physical build must still pass the loader's check_layout.py (without
--exqlem); do not install if it does not fit. The emulator's extended
staging remains an emulator convenience, not extra usable guest memory.

Copy the generated storage/DP5X11 directory to the root of a FAT volume,
including CCSERVER.BIN and CCAPPS.BIN. Pass its **Linux** block device via
dp5.apps=/dev/xxx; startx mounts it read-only and refuses to start if files
are absent. It never copies the executables into RAM. BusyBox and scripts
remain in initramfs; /tmp remains volatile. The default paths assume a FAT
root directory, not the firmware's add-in-specific path.

## Hardware boundary

Neptune's EX-word host filesystem preserves firmware RAM, MMU mappings
and state around every firmware API call. Linux currently destroys that
state in loader-dp5/src/stub.S and owns the whole RAM arena. Calling the
old service dispatcher from Linux is not safe without a new coexistence
architecture. ClassPad's raw NOR Fugue geometry is also not a confirmed
DP5 storage map. The FAT package path is independent of the block
transport; neither native SD nor DP5 internal storage is proven yet.
The storage and physical graphics profile must be treated as experimental.
No flash writes, partition creation, formatting, or firmware calls after
handoff are implemented.

An experimental raw NOR adapter is built into the storage profile. It
registers /dev/dp5fugue only with an explicitly supplied, independently
verified window:

    dp5.fugue=<physical NOR offset>,<128-KiB sector count> dp5.apps=/dev/dp5fugue

There is no default geometry and the window must fit inside the DP5
32-MiB ROM address space. The adapter validates metadata ECC, selects
the lowest version per logical cluster, recognises FAT12/16 (MBR first
partition or superfloppy), and exposes only the read-only FAT partition.
No program/erase operation exists. The map costs 60 bytes per physical
sector (at most 15 KiB); earlier versions are read from flash when needed,
so no temporary 32-bit version table is required. File payload CRC/ECC
correction is not implemented. Do not select a raw window on physical
hardware until the board's storage bus and geometry have been verified.
For the firmware's drv0/crd0 names, a native SD/controller transport or
a separately engineered host-world bridge is still necessary.

Host parser test:

    cc -std=c99 -Wall -Wextra -Werror tools/test_dp5_fugue.c -o /tmp/fugue-test
    /tmp/fugue-test

The test uses disposable synthetic flash only; it is not DP5 hardware evidence.

## Rendering

The pinned TinyX API requires a depth-24/32-bpp root visual; RGB565 is not
a mere config change. The historical st client now draws directly to the
window instead of retaining a duplicate server pixmap. Expose events still
redraw from its character grid. The maximum eliminated pixel storage for
two tiles is approximately 660 KiB at 32 bpp, less borders and gaps;
measure the actual guest rather than treating this as a PSS result.

References: [Neptune stage1](https://github.com/TheRainbowPhoenix/NTOS_SH4/blob/neptune/boot/ntldr/exword/stage1.c),
[Neptune read-only Fugue driver](https://github.com/TheRainbowPhoenix/NTOS_SH4/blob/neptune/drivers/fugue.c),
[ClassPad reader](https://github.com/KaraRyougi/wince-classpad/blob/main/bsp/classpad50/SRC/INC/classpad_fugue.h),
[ClassPad writer](https://github.com/KaraRyougi/wince-classpad/blob/main/bsp/classpad50/SRC/INC/classpad_fuguewr.h).

## Emulator regression (not a physical storage test)

CI also builds the eight-MiB image without IPv4, makes a 2560 KiB FAT12
volume containing the two SH4 executables, encodes it with
tools/mk_dp5_fugue_fixture.py, and uses QEMU's generic loader to place the
read-only synthetic record image at 0x0cc00000 (22 sectors, outside Linux's
configured eight MiB and outside its compressed image staging). The
dp5.fugue_fixture parameter exists **only** in ExQlem builds; no physical
kernel can use it. It is an emulated storage medium, not part of the Linux
RAM budget, and not an image to flash to hardware. QEMU's physical backing
RAM remains 16 MiB. The actual desktop regression must still launch two
st windows, save through vi and report PSS, as in the original profile.
The separate 14 MiB embedded profile remains a regression reference.
