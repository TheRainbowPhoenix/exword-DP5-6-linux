// SPDX-License-Identifier: GPL-2.0-only
/*
 * DP5 text console: draws text straight into the OS frame buffer (VRAM) and sends it to the LCD
 * with dp5_lcd_refresh() (lcd.c). Derived from mach-dp10/console.c (the drawing part), with:
 *  - an own 8x8 font table (font8x8.h) instead of find_font(): no frame buffer console here;
 *  - a tty driver ("ttyDP", like drivers/tty/ttynull.c) so that /dev/console works and the output
 *    of init and the shell appears on the screen. Its device node is /dev/ttyDP0 (numbered, so
 *    that it matches the console name the kernel reports; init opens it to get a controlling tty).
 *    Input: keys.c polls the keyboard and passes characters to dp5_console_rx() below, which
 *    puts them into the tty's flip buffer (the line discipline does echo and line editing);
 *  - polling refresh: a write only marks the screen dirty; a timer (every HZ/10) refreshes it.
 *    Until the timer exists (early boot), and during an oops, every write refreshes at once.
 *
 * 8x8 cells, white on black, 66 x 40. Writes go through the uncached P2 alias, so it works
 * before paging_init() and the DMA sees the data without cache maintenance. Scrolling moves the
 * frame buffer up one text row (slow on uncached memory, so once the timer exists the LCD is
 * refreshed by the timer, not per line). With DP5_LCD_RING = 1 it is a ring instead (see dp5.h).
 * Registered as a boot console in the board setup and as the real console (console_initcall);
 * the kernel drops the boot console when the real one is enabled.
 */
#include <linux/bitmap.h>
#include <linux/console.h>
#include <linux/init.h>
#include <linux/jiffies.h>
#include <linux/timer.h>
#include <linux/tty.h>
#include <linux/tty_driver.h>
#include <linux/tty_flip.h>
#include "dp5.h"
#include "font8x8.h"

#define COLS		(DP5_LCD_W / 8)
#define ROWS		(DP5_LCD_H / 8)
#define FG		0xffff
#define BG		0x0000
#define POLL_DELAY	(HZ / 10)

static unsigned int cur_x, cur_y;
static volatile bool dirty;
static bool polling;
#if DP5_LCD_RING
static bool wrapped;	/* the ring has gone round at least once */
#endif

#ifdef CONFIG_SH_DP5_STORAGE
/* One byte per visible cell, plus a versioned QMP signature.  The shared
 * DMA fragment is used only while the LCD lock excludes graphics. */
static DECLARE_BITMAP(console_dirty_rows, ROWS);
void dp5_console_mark_row(unsigned int row)
{
	set_bit(row, console_dirty_rows);
}
bool dp5_console_take_row(unsigned int row)
{
	return test_and_clear_bit(row, console_dirty_rows);
}
void dp5_console_invalidate(void)
{
	unsigned int row;
	for (row = 0; row < ROWS; row++)
		dp5_console_mark_row(row);
}
static volatile u8 *cells(void)
{
	return (volatile u8 *)(DP5_VRAM_P2 + DP5_TEXT_HEADER_BYTES);
}
static void clear_row(unsigned int row)
{
	unsigned int x;
	for (x = 0; x < COLS; x++)
		cells()[row * COLS + x] = ' ';
	dp5_console_mark_row(row);
}
static void draw_char(unsigned int col, unsigned int row, unsigned char ch)
{
	cells()[row * COLS + col] = (ch >= 0x20 && ch <= 0x7e) ? ch : '?';
	dp5_console_mark_row(row);
}
static void scroll_up(void)
{
	unsigned int i;
	for (i = 0; i < (ROWS - 1) * COLS; i++)
		cells()[i] = cells()[i + COLS];
	clear_row(ROWS - 1);
	dp5_console_invalidate();
}
void dp5_console_raster_row(unsigned int row)
{
	volatile u16 *dst = (volatile u16 *)DP5_CCOMP_DMA_P2;
	unsigned int col, y, x;
	for (col = 0; col < COLS; col++) {
		unsigned char ch = cells()[row * COLS + col];
		const unsigned char *glyph = dp5_font8x8[
			(ch >= 0x20 && ch <= 0x7e) ? ch - 0x20 : '?' - 0x20];
		for (y = 0; y < 8; y++)
			for (x = 0; x < 8; x++)
				dst[y * DP5_LCD_W + col * 8 + x] =
					(glyph[y] & (0x80 >> x)) ? FG : BG;
	}
}
static void newline(void)
{
	cur_x = 0;
	if (cur_y + 1 < ROWS)
		cur_y++;
	else
		scroll_up();
}
static unsigned int top_line(void) { return 0; }
#else
static volatile u16 *vram(void)
{
	return (volatile u16 *)DP5_VRAM_P2;
}

static void clear_row(unsigned int row)
{
	volatile u16 *p = vram() + row * 8 * DP5_LCD_W;
	unsigned int i;

	for (i = 0; i < 8 * DP5_LCD_W; i++)
		p[i] = BG;
}

static void draw_char(unsigned int col, unsigned int row, unsigned char ch)
{
	const unsigned char *glyph = dp5_font8x8[(ch >= 0x20 && ch <= 0x7e) ? ch - 0x20 : '?' - 0x20];
	volatile u16 *p = vram() + row * 8 * DP5_LCD_W + col * 8;
	unsigned int y, x;

	for (y = 0; y < 8; y++, p += DP5_LCD_W) {
		unsigned char bits = glyph[y];

		for (x = 0; x < 8; x++)
			p[x] = (bits & (0x80 >> x)) ? FG : BG;
	}
}

#if DP5_LCD_RING
static void newline(void)
{
	cur_x = 0;
	cur_y = (cur_y + 1) % ROWS;
	if (!cur_y)
		wrapped = true;
	clear_row((cur_y + 1) % ROWS);
}

/* first frame-buffer line to show at the top: once wrapped, the pre-cleared row (blank), so the cursor row is the last one */
static unsigned int top_line(void)
{
	return wrapped ? ((cur_y + 1) % ROWS) * 8 : 0;
}
#else
/* move the whole frame buffer up one text row (32 bit accesses to the uncached alias) and clear the last row */
static void scroll_up(void)
{
	volatile u32 *dst = (volatile u32 *)DP5_VRAM_P2;
	volatile u32 *src = dst + 8 * DP5_LCD_W / 2;
	unsigned int n = (ROWS - 1) * 8 * DP5_LCD_W / 2;

	while (n--)
		*dst++ = *src++;
	clear_row(ROWS - 1);
}

static void newline(void)
{
	cur_x = 0;
	if (cur_y + 1 < ROWS)
		cur_y++;
	else
		scroll_up();
}

static unsigned int top_line(void)
{
	return 0;
}
#endif

#endif /* CONFIG_SH_DP5_STORAGE */
static void refresh(void)
{
	dp5_lcd_refresh(top_line());
}

static void put_text(const char *s, unsigned int n)
{
	unsigned int i;

	for (i = 0; i < n; i++) {
		unsigned char ch = s[i];

		if (ch == '\n') {
			newline();
		} else if (ch == '\r') {
			cur_x = 0;
		} else if (ch == '\b') {
			if (cur_x)
				cur_x--;
		} else if (ch == '\t') {
			cur_x = (cur_x + 8) & ~7u;
			if (cur_x >= COLS)
				newline();
		} else {
			if (cur_x >= COLS)
				newline();
			draw_char(cur_x++, cur_y, ch);
		}
	}
	dirty = true;
	if (!polling || oops_in_progress) {
		dirty = false;
		refresh();
	}
}

static void dp5_con_write(struct console *con, const char *s, unsigned int n)
{
	put_text(s, n);
}

static struct console dp5_boot_console = {
	.name	= "dp5boot",
	.write	= dp5_con_write,
	.flags	= CON_PRINTBUFFER | CON_BOOT,
	.index	= -1,
};

static void clear_screen(void)
{
	unsigned int row;

	for (row = 0; row < ROWS; row++)
		clear_row(row);
}

void __init dp5_early_console_init(void)
{
#ifdef CONFIG_SH_DP5_STORAGE
	unsigned int i;
	volatile u8 *header = (volatile u8 *)DP5_VRAM_P2;
	BUILD_BUG_ON(DP5_TEXT_BYTES > PAGE_SIZE);
	BUILD_BUG_ON(CC_FRAG < 8);
	for (i = 0; i < DP5_TEXT_HEADER_BYTES; i++)
		header[i] = 0;
#endif
	clear_screen();
#ifdef CONFIG_SH_DP5_STORAGE
	for (i = 0; i < DP5_TEXT_HEADER_BYTES; i++)
		header[i] = DP5_TEXT_HEADER[i];
#endif
	register_console(&dp5_boot_console);
}

/* ---- the real console: printk output and /dev/console ---- */

static struct tty_driver *dp5_tty_driver;
static struct tty_port dp5_tty_port;

static struct tty_driver *dp5_con_device(struct console *con, int *index)
{
	*index = 0;
	return dp5_tty_driver;
}

static struct console dp5_console = {
	.name	= "ttyDP",
	.write	= dp5_con_write,
	.device	= dp5_con_device,
	.flags	= CON_PRINTBUFFER,
	.index	= -1,
};

static int __init dp5_console_init(void)
{
	register_console(&dp5_console);
	return 0;
}
console_initcall(dp5_console_init);

static int dp5_tty_open(struct tty_struct *tty, struct file *filp)
{
	return tty_port_open(&dp5_tty_port, tty, filp);
}

static void dp5_tty_close(struct tty_struct *tty, struct file *filp)
{
	tty_port_close(&dp5_tty_port, tty, filp);
}

static void dp5_tty_hangup(struct tty_struct *tty)
{
	tty_port_hangup(&dp5_tty_port);
}

static ssize_t dp5_tty_write(struct tty_struct *tty, const u8 *buf, size_t count)
{
	put_text((const char *)buf, count);
	return count;
}

static unsigned int dp5_tty_write_room(struct tty_struct *tty)
{
	return 4096;
}

static const struct tty_operations dp5_tty_ops = {
	.open		= dp5_tty_open,
	.close		= dp5_tty_close,
	.hangup		= dp5_tty_hangup,
	.write		= dp5_tty_write,
	.write_room	= dp5_tty_write_room,
};

static const struct tty_port_operations dp5_tty_port_ops;

static void dp5_poll(struct timer_list *t);
static DEFINE_TIMER(dp5_poll_timer, dp5_poll);

/* Polling refresh: send the frame buffer only when something was drawn since the last time. */
static void dp5_poll(struct timer_list *t)
{
	if (dirty) {
		dirty = false;
		refresh();
	}
	mod_timer(&dp5_poll_timer, jiffies + POLL_DELAY);
}

/* Keys: characters typed on the keyboard (keys.c) go to the tty as if received from a serial line. */
static bool rx_ready;

void dp5_console_rx(const char *buf, unsigned int n)
{
	if (!rx_ready)
		return;
	tty_insert_flip_string(&dp5_tty_port, buf, n);
	tty_flip_buffer_push(&dp5_tty_port);
}

static int __init dp5_tty_init(void)
{
	struct tty_driver *driver;
	int ret;

	driver = tty_alloc_driver(1, TTY_DRIVER_RESET_TERMIOS | TTY_DRIVER_REAL_RAW);
	if (IS_ERR(driver))
		return PTR_ERR(driver);

	tty_port_init(&dp5_tty_port);
	dp5_tty_port.ops = &dp5_tty_port_ops;

	driver->driver_name = "dp5con";
	driver->name = "ttyDP";
	driver->type = TTY_DRIVER_TYPE_CONSOLE;
	driver->init_termios = tty_std_termios;
	tty_set_operations(driver, &dp5_tty_ops);
	tty_port_link_device(&dp5_tty_port, driver, 0);

	ret = tty_register_driver(driver);
	if (ret < 0) {
		tty_driver_kref_put(driver);
		tty_port_destroy(&dp5_tty_port);
		return ret;
	}
	dp5_tty_driver = driver;

	rx_ready = true;
	polling = true;
	mod_timer(&dp5_poll_timer, jiffies + POLL_DELAY);
	return 0;
}
device_initcall(dp5_tty_init);
