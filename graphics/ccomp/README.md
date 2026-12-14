# ccomp: small EX-word Linux compositor

Based on the fully passing USB networking commit 2001fac40cb22fce146f8a24729c6809d7bbf091.
Launch ccomp at the local console (PTY shell), or ccompdemo for a
deterministic text-input demo. AUDIO/volume (F12 in ExQlem) toggles the
partial keyboard. Physical letters still type normally. Arrows select,
ENTER inserts the selected symbol, SPACE/TAB/BKSP/ENTER and PAGE/QUIT
are on the bottom row. BACK exits demo; the normal shell receives Ctrl-C.
QUIT in the keyboard exits the compositor and restores the original tty.
No automatic graphical boot; existing C, Java and networking tests
are retained.

## Rendering

The calculator-specific Azur pipeline at 70e92c47f5d35c6d6b1a0dde73c8346966b8d7a6
is ported in graphics/ccomp/azrp.c: original packed index/bump allocator,
quicksort and shader registration; custom immutable RGB565 cell shader
and dirty fragment dispatch. It does NOT use desktop SDL/OpenGL or link
gint. 528*16*2 = 16896 bytes exceeds 16 KiB, so use 8 rows = 8448 bytes.
There is no full framebuffer in ccomp; two small cell grids hold the
current and previously committed opaque scene. Dirty cells are compared
exactly, horizontal range rounded to 16 pixels for DMAC, at most one
window per 8-row strip. Only damaged strips are queued and rendered,
and unchanged frames do no LCD writes. The kernel sends packed windows
via DMAC0 channel 3, with R61523 0x2a/0x2b/0x2c and EX-word +40 Y
offset from gint-exword commit 3663488ded56a4f63907ffa02f953f9cc3537c6f.
Console and compositor share an LCD lock but not their backing memory.
The exclusive device is root-only and validates every rectangle; closing
restores the full window and console. Staging at 0x0cf60000 is specific
to the emulated 16 MiB RAM. No physical hardware claim.

The fragment storage is aligned ordinary RAM, not privileged XYRAM.
DSP repeat instructions and X/Y SRAM ownership are not implemented:
Linux userland must not touch those registers/addresses until a
kernel-managed context and tested mapping exist. No transparency,
blur, dragging, continuous animations, or GPU. The terminal is a
plain ASCII PTY frontend, not a full ANSI/VT emulator or general
multi-client window protocol. The tiling is fixed terminal + system
sidebar + bottom keyboard; touch is not yet wired to Linux input.
The keyboard symbol pages and AUDIO toggle are adapted from Toybox
takeover commit 5b6576c7284e00f6d9f58caa72a88f69f2766777.

The supplied WinCE ClassPad50 reference confirms a similar dirty-box
approach (classpad_ddi.cpp DirtyRect/SetWindow) and that SR.BL and TMU
interrupt ordering matters for SLEEP (sleep.src, timer.c OEMIdle).
We keep the already passing Linux timer ABI and normal idle; the
ClassPad hypercall/rotation paths are not transplanted to EX-word.

## Tests

Host test uses the same queue, shader, damage and keyboard code with a
memory sink (only the test allocates full VRAM). It verifies initial
full render, zero-work idle, 104-row overlay, selection damage and
actual SPACE insertion. PPM snapshots and metrics are retained.
Guest CI runs all original stock add-in and network tests first, then
starts ccompdemo via the physical keyboard; checks actual LCD screenshots
for initial colors, unchanged idle, bottom-only keyboard update,
selection damage, space insertion, hide and console restoration.

First host regression (49213467344): initial 168960 pixels, idle 0,
keyboard 54912, selection 2560, space 256. No FPS claim until real
hardware is profiled. A 10 ms full screen transfer is the user's DP6
measurement, not a benchmark of this port.

The guest test additionally quantizes actual LCD captures to RGB565
and compares them with the host's rendered desktop, keyboard and
restored PPMs. It requires the demo's exact total of 71 submitted
windows and 284160 pixels across six state changes (including the
first full frame). Finally, it launches the actual PTY shell and
types echo ccproof using physical letters and the on-screen SPACE,
requires the standalone ccproof output, exits, and checks restoration.
The opaque shader precomputes four native-endian RGB565 pixel pairs
per cell, then uses aligned longword writes without per-pixel branches.
