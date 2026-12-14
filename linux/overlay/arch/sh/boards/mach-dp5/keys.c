// SPDX-License-Identifier: GPL-2.0-only
/*
 * DP5 (XD-A4850) keyboard: polls the key scanner and types the keys into the console tty.
 *
 * The scanner (KEYSC, A44B0000..) leaves the key matrix in six 16 bit words: a pressed key
 * reads 1, one bit per key (49 keys on the real device).
 * Key code c of the SDK (keypad.c) sits at row = c % 10, column = c / 10 - 1, word = row / 2,
 * bit = column + 8 * (row % 2). This is the same layout as mach-dp10/keys.c.
 *
 * No interrupt: the INTC line of the KEYSC is not known on the DP5. A kernel timer reads the
 * six words every 10 ms (the shortest press seen on the device was about 20 ms) and every
 * 0 -> 1 edge is turned into characters by the table below (docs/linux/dp5-keymap.md). No input
 * subsystem and no VT: the characters go straight to the console tty (dp5_console_rx() in
 * console.c), the line discipline does echo and line editing. No auto repeat.
 *
 * Writes: NONE by default (the driver only reads the six words). Whether the scanner still
 * runs after the OS was stopped by the loader is unknown. With "dp5keys.init=1" on the kernel
 * command line the driver first writes the scanner set-up of the DP10 BIOS (11 writes to
 * A44B000C..A44B001C, listed in dp5_keys_hw_init()); the DP5 may need it or may not.
 * The mode is printed once at boot: "dp5keys: poll 10ms, init=0".
 *
 * Diagnostics: with "dp5keys.trace=1" the raw six words of the first 8 scans that show a new
 * key press are printed (printk), so that a dead scanner can be told from a dead tty.
 * Both options reach the kernel only through the command line built into the image
 * (linux/build.sh DP5_CMDLINE=...): the loader passes none.
 */
#include <linux/moduleparam.h>
#undef MODULE_PARAM_PREFIX
#define MODULE_PARAM_PREFIX "dp5keys."
#include <linux/delay.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/jiffies.h>
#include <linux/printk.h>
#include <linux/timer.h>
#include "dp5.h"

#define KY_WORDS	6
#define KY_IDS		(KY_WORDS * 16)
#define POLL_MS		10
/* id of the SDK key code c: word * 16 + bit */
#define KC(c)		(((((c) % 10) >> 1) * 16) + ((((c) % 10) & 1) * 8) + ((c) / 10 - 1))
#define KY_REG(off)	((void __iomem *)(DP5_KEY_BASE + (off)))

static bool init_opt;
module_param_named(init, init_opt, bool, 0);
static bool trace_opt;
module_param_named(trace, trace_opt, bool, 0);
#define TRACE_MAX	8

/* special values of the table (above ASCII) */
enum { K_NONE = 0, K_UP = 0x80, K_DOWN, K_RIGHT, K_LEFT, K_PGUP, K_PGDN };

/* what a key types: plain, with SHIFT, with SYMBOL, with SYMBOL and SHIFT (0 = same as SYMBOL) */
struct keydef {
	unsigned char n, s, y, ys;
};

static const struct keydef keytab[KY_IDS] = {
	/* letters, upper row: digits on SYMBOL, shifted symbols on SYMBOL + SHIFT */
	[KC(23)] = { 'q', 'Q', '1', '!' }, [KC(33)] = { 'w', 'W', '2', '@' },
	[KC(24)] = { 'e', 'E', '3', '#' }, [KC(25)] = { 'r', 'R', '4', '$' },
	[KC(35)] = { 't', 'T', '5', '%' }, [KC(57)] = { 'y', 'Y', '6', '^' },
	[KC(26)] = { 'u', 'U', '7', '&' }, [KC(36)] = { 'i', 'I', '8', '*' },
	[KC(27)] = { 'o', 'O', '9', '(' }, [KC(28)] = { 'p', 'P', '0', ')' },
	/* middle row */
	[KC(43)] = { 'a', 'A', '-', '~' }, [KC(34)] = { 's', 'S', '=', '`' },
	[KC(44)] = { 'd', 'D', '_', '[' }, [KC(45)] = { 'f', 'F', '+', ']' },
	[KC(67)] = { 'g', 'G', ';', '{' }, [KC(66)] = { 'h', 'H', ':', '}' },
	[KC(46)] = { 'j', 'J', '"', '?' }, [KC(37)] = { 'k', 'K', '\'', 0 },
	[KC(38)] = { 'l', 'L', '|', 0 },
	/* bottom row */
	[KC(63)] = { 'z', 'Z', ',', 0 }, [KC(54)] = { 'x', 'X', '.', 0 },
	[KC(55)] = { 'c', 'C', '/', 0 }, [KC(65)] = { 'v', 'V', '\\', 0 },
	[KC(85)] = { 'b', 'B', ' ', 0 }, [KC(56)] = { 'n', 'N', '>', 0 },
	[KC(47)] = { 'm', 'M', '<', 0 },
	/* control and cursor keys (the same with every layer) */
	[KC(76)] = { '\n', '\n', '\n', '\n' },		/* ENTER */
	[KC(58)] = { 0x7f, 0x7f, 0x7f, 0x7f },		/* BACKSPACE (the tty's ERASE) */
	[KC(68)] = { ' ', ' ', ' ', ' ' },		/* AUDIO: the space bar is not identified yet; a guess */
	[KC(75)] = { 0x03, 0x03, 0x03, 0x03 },		/* BACK = Ctrl-C */
	[KC(74)] = { 0x04, 0x04, 0x04, 0x04 },		/* JUMP = Ctrl-D */
	[KC(64)] = { 0x15, 0x15, 0x15, 0x15 },		/* ZOOM = Ctrl-U (kill the line) */
	[KC(73)] = { '\t', '\t', '\t', '\t' },		/* HISTORY = Tab */
	[KC(77)] = { K_UP, K_UP, K_UP, K_UP }, [KC(86)] = { K_DOWN, K_DOWN, K_DOWN, K_DOWN },
	[KC(88)] = { K_RIGHT, K_RIGHT, K_RIGHT, K_RIGHT }, [KC(87)] = { K_LEFT, K_LEFT, K_LEFT, K_LEFT },
	[KC(83)] = { K_PGUP, K_PGUP, K_PGUP, K_PGUP }, [KC(84)] = { K_PGDN, K_PGDN, K_PGDN, K_PGDN },
};

#define ID_SHIFT	KC(53)
#define ID_SYMBOL	KC(48)

static u16 prev[KY_WORDS];

static bool key_down(const u16 *w, unsigned int id)
{
	return w[id >> 4] & BIT(id & 15);
}

/* the characters a key press types, in 'out' (up to 3); returns the count */
static unsigned int key_chars(unsigned int id, bool shift, bool symbol, char *out)
{
	const struct keydef *k = &keytab[id];
	unsigned char c;

	if (symbol && shift)
		c = k->ys ? k->ys : k->y;
	else if (symbol)
		c = k->y;
	else if (shift)
		c = k->s;
	else
		c = k->n;
	switch (c) {
	case K_NONE:
		return 0;
	case K_UP: case K_DOWN: case K_RIGHT: case K_LEFT:
		out[0] = 0x1b;
		out[1] = '[';
		out[2] = "ABCD"[c - K_UP];
		return 3;
	case K_PGUP: case K_PGDN:
		out[0] = 0x1b;
		out[1] = '[';
		out[2] = c == K_PGUP ? '5' : '6';
		return 3;	/* the closing '~' is added by the caller */
	}
	out[0] = c;
	return 1;
}

static void dp5_keys_poll(struct timer_list *t);
static DEFINE_TIMER(dp5_keys_timer, dp5_keys_poll);

static void dp5_keys_poll(struct timer_list *t)
{
	u16 now[KY_WORDS];
	unsigned int k, b, n;
	static unsigned int traced;
	bool shift, symbol, edge_seen = false;

	for (k = 0; k < KY_WORDS; k++)
		now[k] = __raw_readw(KY_REG(2 * k));
	shift = key_down(now, ID_SHIFT);
	symbol = key_down(now, ID_SYMBOL);
	for (k = 0; k < KY_WORDS; k++) {
		u16 edge = now[k] & ~prev[k];

		for (b = 0; edge; b++, edge >>= 1) {
			char out[4];

			if (!(edge & 1))
				continue;
			edge_seen = true;
#if defined(CONFIG_SH_DP5_CCOMP)
			/* AUDIO toggles the symbol keyboard only while ccomp owns LCD. */
			if (dp5_lcd_owned() && k * 16 + b >= KC(21) &&
			    k * 16 + b <= KC(51)) {
				/* Physical F1..F4: SS3 P..S, only in graphics mode. */
				out[0] = 0x1b;
				out[1] = 'O';
				out[2] = 'P' + k * 16 + b - KC(21);
				n = 3;
			} else if (k * 16 + b == KC(68) && dp5_lcd_owned()) {
				out[0] = 0x1d;
				n = 1;
			} else
#endif
			n = key_chars(k * 16 + b, shift, symbol, out);
			if (n == 3 && (out[2] == '5' || out[2] == '6'))
				out[n++] = '~';
			if (n)
				dp5_console_rx(out, n);
		}
		prev[k] = now[k];
	}
	if (trace_opt && edge_seen && traced < TRACE_MAX) {
		traced++;
		pr_info("dp5keys: w=%04x.%04x.%04x.%04x.%04x.%04x\n", now[0], now[1], now[2], now[3], now[4], now[5]);
	}
	mod_timer(&dp5_keys_timer, jiffies + max(1UL, msecs_to_jiffies(POLL_MS)));
}

/* The scanner set-up of the DP10 BIOS (mach-dp10/keys.c, dp10_keys_hw_init). Only with dp5keys.init=1. */
static void dp5_keys_hw_init(void)
{
	__raw_writew(0x0000, KY_REG(0x0c));	/*  1 */
	udelay(100);
	__raw_writew(0x8000, KY_REG(0x0c));	/*  2 */
	__raw_writew(0x00ff, KY_REG(0x14));	/*  3 */
	__raw_writew(0x7e00, KY_REG(0x14));	/*  4 */
	__raw_writew(0x8052, KY_REG(0x0e));	/*  5 */
	__raw_writew(0x07c8, KY_REG(0x18));	/*  6 */
	__raw_writew(0x0000, KY_REG(0x16));	/*  7 */
	__raw_writew(0x0fff, KY_REG(0x1a));	/*  8 */
	__raw_writew(0x00ff, KY_REG(0x1c));	/*  9 */
	__raw_writew(0x0200, KY_REG(0x10));	/* 10 */
	__raw_writew(0x7e00, KY_REG(0x14));	/* 11 */
}

static int __init dp5_keys_init(void)
{
	unsigned int k;

	if (init_opt)
		dp5_keys_hw_init();
	/* keys held now are the baseline, not presses */
	for (k = 0; k < KY_WORDS; k++)
		prev[k] = __raw_readw(KY_REG(2 * k));
	pr_info("dp5keys: poll %dms, init=%d%s\n", POLL_MS, init_opt, trace_opt ? ", trace" : "");
	mod_timer(&dp5_keys_timer, jiffies + max(1UL, msecs_to_jiffies(POLL_MS)));
	return 0;
}
device_initcall(dp5_keys_init);
