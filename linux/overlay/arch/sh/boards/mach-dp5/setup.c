// SPDX-License-Identifier: GPL-2.0-only
/*
 * CASIO EX-word DATAPLUS 5 (XD-A4850) board support.
 *
 * Same shape as mach-dp10: the kernel is started by a loader with the MMU off.
 * Memory: 8 MiB at 0x0c000000. The OS frame buffer (0x0c200000, 0x52800 bytes) is
 * reserved for the console (console.c), which sends it to the LCD with DMAC0 ch3 (lcd.c).
 */
#include <linux/init.h>
#include <linux/cpu.h>
#include <linux/kernel.h>
#include <linux/memblock.h>
#include <asm/machvec.h>
#include "dp5.h"

static void __init dp5_setup(char **cmdline_p)
{
	dp5_early_console_init();
#if defined(CONFIG_SH_DP5_EXQLEM) && defined(CONFIG_INET)
	/* ExQlem SH SLEEP/BL can strand timer-driven tasks while USB is
	 * active (outbound ping stalled in default_idle in run 49206341114).
	 * Use generic polling idle, with IRQs enabled, only in this profile.
	 * Do not change real-hardware idle or the actual TMU clock rate. */
	cpu_idle_poll_ctrl(true);
	pr_info("DP5 ExQlem: polling idle for USB timer progress\n");
#endif
	pr_info("CASIO EX-word DATAPLUS 5 board support (boot protocol as DP10 v1)\n");
}

static void __init dp5_mem_reserve(void)
{
	memblock_reserve(DP5_VRAM_PHYS, DP5_VRAM_RESERVE);
}

static struct sh_machine_vector mv_dp5 __initmv = {
	.mv_name	= "CASIO DP5",
	.mv_setup	= dp5_setup,
	.mv_mem_reserve	= dp5_mem_reserve,
};
