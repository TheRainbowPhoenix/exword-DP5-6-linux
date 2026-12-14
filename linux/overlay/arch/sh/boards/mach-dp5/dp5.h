/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * CASIO EX-word DATAPLUS 5 (XD-A4850) board definitions.
 *
 * The LCD transfer follows the public SDK's lcdc.c (libdataplus). The frame buffer format
 * (RGB565) is as the SDK's create_rgb16.
 */
#ifndef __DP5_H
#define __DP5_H

#include <linux/mm.h>
#include <linux/sizes.h>

/* OS frame buffer: 528x320, 16 bit per pixel (RGB565 as the SDK's create_rgb16). */
#if defined(CONFIG_SH_DP5_STORAGE)
/* Keep the established console physical address for QMP and the loader.
 * Only one page of character cells and the fragment DMA buffer are reserved;
 * the remaining former framebuffer pages are available to Linux. */
#define DP5_VRAM_PHYS           (CONFIG_MEMORY_START + CONFIG_MEMORY_SIZE - 0x60000UL)
#define DP5_VRAM_P2             (DP5_VRAM_PHYS | 0xa0000000UL)
#elif defined(CONFIG_SH_DP5_CCOMP)
/* Networking enlarges the kernel. Keep VRAM out of Linux's lower 8 MiB
 * and away from the compressed image/stub at 0x0c800000..0x0c9fffff. */
#define DP5_VRAM_PHYS		0x0cf00000UL
#define DP5_VRAM_P2		0xacf00000UL
#else
#define DP5_VRAM_PHYS		0x0c200000UL
#define DP5_VRAM_P2		0xac200000UL
#endif
#define DP5_LCD_W		528
#define DP5_LCD_H		320
#define DP5_VRAM_BYTES		(DP5_LCD_W * DP5_LCD_H * 2)	/* 0x52800 */
#ifdef CONFIG_SH_DP5_STORAGE
#define DP5_TEXT_HEADER "DP5TEXT1"
#define DP5_TEXT_HEADER_BYTES 8
#define DP5_TEXT_BYTES (DP5_TEXT_HEADER_BYTES + (DP5_LCD_W / 8) * (DP5_LCD_H / 8))
#define DP5_VRAM_RESERVE ALIGN(DP5_TEXT_BYTES, PAGE_SIZE)
void dp5_console_raster_row(unsigned int row);
void dp5_console_mark_row(unsigned int row);
bool dp5_console_take_row(unsigned int row);
void dp5_console_invalidate(void);
#else
#define DP5_VRAM_RESERVE	ALIGN(DP5_VRAM_BYTES, PAGE_SIZE)
#endif
#ifdef CONFIG_SH_DP5_CCOMP
#include "ccomp_abi.h"
#ifdef CONFIG_SH_DP5_STORAGE
#define DP5_CCOMP_DMA_PHYS (DP5_VRAM_PHYS + DP5_VRAM_RESERVE)
#define DP5_CCOMP_DMA_LIMIT (CONFIG_MEMORY_START + CONFIG_MEMORY_SIZE)
#else
#define DP5_CCOMP_DMA_PHYS 0x0cf60000UL
#define DP5_CCOMP_DMA_LIMIT 0x0d000000UL
#endif
#define DP5_CCOMP_DMA_P2 (DP5_CCOMP_DMA_PHYS | 0xa0000000UL)
#define DP5_CCOMP_DMA_RESERVE ALIGN(CC_W * CC_FRAG * 2, PAGE_SIZE)
#endif

/* External LCD IC: 16 bit port (area 5) and the register-select pin on PORTR bit 4 (0 = command). */
#define DP5_LCD_PORT_PHYS	0x14000000UL
#define DP5_LCD_PORT_P2		0xb4000000UL
#define DP5_PORTR		0xa405013cUL
#define DP5_PORTR_RS		0x10

/* Key scanner (KEYSC): six 16 bit words, one bit per key, pressed = 1 (docs/linux/dp5-keymap.md) */
#define DP5_KEY_BASE		0xa44b0000UL

/* DMAC0 channel 3 (the registers the SDK uses) */
#define DP5_DMAC0_SAR3		0xfe008050UL
#define DP5_DMAC0_DAR3		0xfe008054UL
#define DP5_DMAC0_TCR3		0xfe008058UL
#define DP5_DMAC0_CHCR3		0xfe00805cUL
#define DP5_DMAC0_DMAOR		0xfe008060UL

/*
 * Screen scrolling. 0 (default): the text scrolls by moving the frame buffer up one text row, and the
 * whole frame buffer goes to the LCD in ONE transfer after one 0x2C, exactly as the SDK does.
 * 1: the frame buffer is a ring of rows, shown in order by two DMA transfers (cheap, but assumes the
 * LCD IC keeps its write pointer across the two; not confirmed on the device).
 */
#define DP5_LCD_RING		0

void dp5_lcd_refresh(unsigned int top);
#if defined(CONFIG_SH_DP5_CCOMP)
bool dp5_lcd_owned(void);
int dp5_lcd_claim(void);
void dp5_lcd_release(void);
int dp5_lcd_present(unsigned int x, unsigned int y, unsigned int w, unsigned int h);
#endif
void dp5_early_console_init(void);
void dp5_console_rx(const char *buf, unsigned int n);	/* keys.c: type characters into the console tty */

#endif /* __DP5_H */
