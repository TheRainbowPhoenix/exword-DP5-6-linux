/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef DP5_CCOMP_ABI_H
#define DP5_CCOMP_ABI_H
#define CC_W 528
#define CC_H 320
#define CC_FRAG 8
#define CC_AUDIO 0x1d
/* Native-endian; one packed RGB565 rectangle per write.
 * x and width multiples of 16 pixels, h <= 8. */
struct cc_window { unsigned short x,y,w,h; };
#endif
