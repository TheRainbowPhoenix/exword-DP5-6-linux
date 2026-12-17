// SPDX-License-Identifier: GPL-2.0-only
/*
 * CASIO EX-word DATAPLUS 5 (XD-A4850) board support.
 *
 * Same shape as mach-dp10: the kernel is started by a loader with the MMU off.
 * Memory: 8 MiB at 0x0c000000. The OS frame buffer (0x0c200000, 0x52800 bytes) is
 * reserved for the console (console.c), which sends it to the LCD with DMAC0 ch3 (lcd.c).
 */
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/memblock.h>
#include <asm/machvec.h>
#include "dp5.h"

static void __init dp5_setup(char **cmdline_p)
{
	dp5_early_console_init();
	pr_info("CASIO EX-word DATAPLUS 5 board support (boot protocol as DP10 v1)\n");
#if defined(CONFIG_SH_DP5_HW_D6600) || defined(CONFIG_SH_DP5_HW_A8500)
	pr_info("dp5: physical RAM %lu MiB at 0x%08lx; boot staging reclaimable\n",
		(unsigned long)CONFIG_MEMORY_SIZE / (1024 * 1024),
		(unsigned long)CONFIG_MEMORY_START);
#endif
#ifdef CONFIG_SH_DP5_STORAGE
	pr_info("dp5: compact console %lu KiB, shared LCD DMA %lu KiB\n",
		(unsigned long)DP5_VRAM_RESERVE / 1024,
		(unsigned long)DP5_CCOMP_DMA_RESERVE / 1024);
#endif
}

static void __init dp5_mem_reserve(void)
{
	/* Physical Linux takes over all installed RAM. The compressed boot image
	 * and handoff stub are dead at this point; do not reserve their arena. */
	memblock_reserve(DP5_VRAM_PHYS, DP5_VRAM_RESERVE);
#ifdef CONFIG_SH_DP5_STORAGE
	memblock_reserve(DP5_CCOMP_DMA_PHYS, DP5_CCOMP_DMA_RESERVE);
#endif
}

static struct sh_machine_vector mv_dp5 __initmv = {
	.mv_name	= "CASIO DP5",
	.mv_setup	= dp5_setup,
	.mv_mem_reserve	= dp5_mem_reserve,
};
