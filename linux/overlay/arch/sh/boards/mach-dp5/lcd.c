// SPDX-License-Identifier: GPL-2.0-only
/*
 * DP5 LCD refresh: the ONLY place that knows how to make the panel show what is in the
 * frame buffer. It repeats the SDK's lcdc_copy_vram() (libdataplus src/graphics/lcdc.c):
 *
 *  1. command 0x2C (memory write): PORTR bit 4 cleared, 0x2C written to the LCD port, PORTR
 *     bit 4 set again (read-modify-write).
 *  2. DMAC0 ch3 copies the frame buffer to the LCD port (fixed destination), as the SDK does
 *     for the whole 0x52800 bytes: TCR3 = pixels/16 units of 32 bytes, CHCR3 = 0x40101401,
 *     DMAOR.DME set last, wait for TE.
 *
 * The panel window (commands 0x2A / 0x2B, the SDK's lcdc_set_window) is NOT written: a test
 * add-in that used only these two steps drew full screens on the real XD-A4850, so the OS leaves the
 * full-screen window set. The LCD IC initialisation (power, clocks, display on) is done by the OS
 * and is not repeated either. Nothing but PORTR bit 4, the LCD port (0x2C) and the DMAC0 ch3
 * registers is written.
 *
 * Default (top = 0): ONE transfer of the whole frame buffer after one 0x2C, as the SDK does.
 * Only with DP5_LCD_RING (dp5.h) the console passes top > 0 and the frame buffer is sent in two
 * pieces after one 0x2C: lines top..319, then lines 0..top-1. That assumes the panel's write
 * pointer goes on across the two transfers (as with the MIPI DCS memory write); not confirmed
 * on the device.
 *
 * Every wait is bounded, so a missing status bit cannot hang the kernel. Calls are serialised
 * with a raw spinlock (printk may come from any context).
 */
#include <linux/io.h>
#include <linux/kernel.h>
#include <linux/spinlock.h>
#include "dp5.h"

#define DMA_WAIT_MAX	2000000u	/* reads of CHCR3; shrunk to 16 after one timeout */

static DEFINE_RAW_SPINLOCK(dp5_lcd_lock);
static unsigned long dma_wait = DMA_WAIT_MAX;
#if defined(CONFIG_SH_DP5_CCOMP)
#include "ccomp_abi.h"
static bool graphics_owner;
bool dp5_lcd_owned(void) { return READ_ONCE(graphics_owner); }
#endif

static inline void synco(void)
{
	asm volatile(".word 0x00ab" ::: "memory");	/* synco (SH-4A) */
}

static inline void port_write(u16 v)
{
	__raw_writew(v, (void __iomem *)DP5_LCD_PORT_P2);
	synco();
}

static void portr_set(u8 mask, bool on)
{
	u8 v = __raw_readb((void __iomem *)DP5_PORTR);

	__raw_writeb(on ? (v | mask) : (v & ~mask), (void __iomem *)DP5_PORTR);
	synco();
}

static void panel_cmd(u16 cmd)
{
	portr_set(DP5_PORTR_RS, false);
	port_write(cmd);
	portr_set(DP5_PORTR_RS, true);
}

#if defined(CONFIG_SH_DP5_CCOMP)
static void panel_window(unsigned int x, unsigned int y, unsigned int w, unsigned int h)
{
	unsigned int x2 = x + w - 1, y2;
	y += 40; /* EX-word R61523 offset, unlike ClassPad */
	y2 = y + h - 1;
	panel_cmd(0x2a);
	port_write((x >> 8) & 3); port_write(x & 255);
	port_write((x2 >> 8) & 3); port_write(x2 & 255);
	panel_cmd(0x2b);
	port_write((y >> 8) & 3); port_write(y & 255);
	port_write((y2 >> 8) & 3); port_write(y2 & 255);
}
#endif
/* Packed RGB565 transfer; source is physical, count multiple of 16. */
static bool dma_pixels(unsigned long phys, unsigned int pixels)
{
	unsigned long n = dma_wait;
	u16 dmaor;

	__raw_writel(pixels >> 4, (void __iomem *)DP5_DMAC0_TCR3);
	__raw_writel(phys, (void __iomem *)DP5_DMAC0_SAR3);
	__raw_writel(DP5_LCD_PORT_PHYS, (void __iomem *)DP5_DMAC0_DAR3);
	dmaor = __raw_readw((void __iomem *)DP5_DMAC0_DMAOR);
	__raw_writew(dmaor & 0xfffe, (void __iomem *)DP5_DMAC0_DMAOR);
	__raw_writel(0x40101401, (void __iomem *)DP5_DMAC0_CHCR3);
	__raw_writew(__raw_readw((void __iomem *)DP5_DMAC0_DMAOR) | 1, (void __iomem *)DP5_DMAC0_DMAOR);
	while (!(__raw_readl((void __iomem *)DP5_DMAC0_CHCR3) & 2) && n)
		n--;
	dma_wait = n ? DMA_WAIT_MAX : 16;
	if (!n)
		__raw_writel(0, (void __iomem *)DP5_DMAC0_CHCR3);
	return n != 0;
}
#ifndef CONFIG_SH_DP5_STORAGE
static void dma_lines(unsigned int first, unsigned int lines)
{
	dma_pixels(DP5_VRAM_PHYS + first * DP5_LCD_W * 2, DP5_LCD_W * lines);
}
#endif
#if defined(CONFIG_SH_DP5_CCOMP)
int dp5_lcd_claim(void)
{
	unsigned long flags;
	int ret = 0;
	raw_spin_lock_irqsave(&dp5_lcd_lock, flags);
	if (graphics_owner)
		ret = -EBUSY;
	else
		WRITE_ONCE(graphics_owner, true);
	raw_spin_unlock_irqrestore(&dp5_lcd_lock, flags);
	return ret;
}
void dp5_lcd_release(void)
{
	unsigned long flags;
	raw_spin_lock_irqsave(&dp5_lcd_lock, flags);
#ifdef CONFIG_SH_DP5_STORAGE
	/* The panel contains X11 pixels; every text row must be restored. */
	dp5_console_invalidate();
#endif
	WRITE_ONCE(graphics_owner, false);
	raw_spin_unlock_irqrestore(&dp5_lcd_lock, flags);
	dp5_lcd_refresh(0);
}
int dp5_lcd_present(unsigned int x, unsigned int y, unsigned int w, unsigned int h)
{
	unsigned long flags;
	int ret;
	raw_spin_lock_irqsave(&dp5_lcd_lock, flags);
	if (!graphics_owner)
		ret = -EPERM;
	else {
		panel_window(x, y, w, h);
		panel_cmd(0x2c);
		ret = dma_pixels(DP5_CCOMP_DMA_PHYS, w * h) ? 0 : -EIO;
	}
	raw_spin_unlock_irqrestore(&dp5_lcd_lock, flags);
	return ret;
}
#endif

void dp5_lcd_refresh(unsigned int top)
{
	unsigned long flags;
	bool bypass = oops_in_progress;

	/* oops / panic: go on even if the lock is held (UP: the holder cannot run again) */
	if (bypass)
		local_irq_save(flags);
	else
		raw_spin_lock_irqsave(&dp5_lcd_lock, flags);
#if defined(CONFIG_SH_DP5_CCOMP)
	if (graphics_owner && !bypass) {
		raw_spin_unlock_irqrestore(&dp5_lcd_lock, flags);
		return;
	}
#ifndef CONFIG_SH_DP5_STORAGE
	panel_window(0, 0, DP5_LCD_W, DP5_LCD_H);
#endif
#endif
#ifdef CONFIG_SH_DP5_STORAGE
	/* Use precisely the same aligned fragment DMA operation as ccomp.
	 * Explicit windows avoid relying on continuation of the LCD write
	 * pointer across separate DMA transfers. */
	if (bypass)
		dp5_console_invalidate();
	for (top = 0; top < DP5_LCD_H; top += 8) {
		if (!dp5_console_take_row(top / 8))
			continue;
		dp5_console_raster_row(top / 8);
		panel_window(0, top, DP5_LCD_W, 8);
		panel_cmd(0x2c);
		if (!dma_pixels(DP5_CCOMP_DMA_PHYS, DP5_LCD_W * 8)) {
			dp5_console_mark_row(top / 8);
			break;
		}
	}
#else
	if (top >= DP5_LCD_H)
		top = 0;
	panel_cmd(0x2c);
	dma_lines(top, DP5_LCD_H - top);
	if (top)
		dma_lines(0, top);
#endif
	if (bypass)
		local_irq_restore(flags);
	else
		raw_spin_unlock_irqrestore(&dp5_lcd_lock, flags);
}
