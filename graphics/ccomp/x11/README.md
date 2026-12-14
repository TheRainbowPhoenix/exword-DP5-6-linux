# Native X11 low-memory profile

Buildroot / musl, big-endian SH4A no-FPU, 14 MiB Linux managed memory for emulator bring-up. The 8 MiB profile
(DP5_X11_RAM=8) currently runs out of memory unpacking the initramfs.
This is not a physical-device RAM claim. The emulator's display buffers
remain above the 14 MiB Linux boundary. Compressed boot staging is
expanded to 4 MiB; the kernel must still expand below 0x0c800000.
The original non-emulator loader layout is unchanged.
No Alpine root filesystem: it has no official SH4 target, and adding apk
and a distribution root would cost RAM. The existing BusyBox 1.38 root
provides vi, sh, ps, free, wc, cmp, and the original utilities.

- TinyX db4a12b4d2ca65420432ad59f62200a42a4556e3: real X11 server.
- CATWM 3b07872258a275fa013257b2c82206a6f4070e5e: upstream tiny tiler,
  only Xlib. Smaller borders, master/stack layout, no compositor copies.
- st 223909e008bae6fce33cc1ad72e8480fc36805ca: actual historical
  suckless terminal (2010), deliberately before Xft/Fontconfig/FreeType.
  Fixed core X bitmap font, VT100, small starting geometry, packed
  TrueColor palette, compatibility fixes. It is not current st, and is
  appropriate only for this isolated prototype, not untrusted input.
- BusyBox vi: actual editor running in a PTY of st.
- ccapps: CATWM, st and geometry probe share one static Xlib ELF;
  separate native processes communicate via the ordinary X11 protocol.

startx starts two st windows: shell and vi demonstration. AUDIO/F12
opens the symbol keyboard; SPACE, TAB, BKSP, ENTER, PAGE, NEXT (Alt-Tab),
ESC and QUIT. Test inserts cc proof with physical keys and OSK SPACE,
uses OSK ESC then ZZ, checks the actual saved file. The host test uses
real upstream st + host BusyBox vi and the guest test does the same on SH4.
The guest prints RSS, high-water RSS and proportional resident memory
(PSS) of WM, terminal, editor and server. The 1 MiB app target is assessed
as PSS (shared code apportioned); RSS also retained. Server is separate.
PSS does not include all kernel/initramfs costs; actual MemTotal and
MemAvailable are printed. No hardware FPS or RAM claim until measured.

Docker actions and Dockerfile copied from ci/dp5-exqlem-container
34a5296616437b3e615af41493e50ae161e41611; cache keys retain exact base
image digest and Dockerfile hash. No private release ZIP fetch.
