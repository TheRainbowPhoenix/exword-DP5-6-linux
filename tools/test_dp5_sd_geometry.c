/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include "../linux/overlay/arch/sh/boards/mach-dp5/sd_geometry.h"
int main(void)
{
    sd_u32 arg;
    /* ExQlem CSD v2: 17 MiB, C_SIZE=33. */
    assert(dp5_sd_csd_blocks(33U << 8, 9U << 8, 1U << 22, 1) == 34816);
    /* CSD v1: READ_BL_LEN=9, C_SIZE=4095, C_SIZE_MULT=7 (1 GiB). */
    assert(dp5_sd_csd_blocks((1023U << 22) | (7U << 7), (9U << 8) | 3, 0, 0) == 2097152);
    /* 1 GiB SDHC/SDSC address representation. */
    assert(dp5_sd_arg(1234, 1, &arg) == 0 && arg == 1234);
    assert(dp5_sd_arg(1234, 0, &arg) == 0 && arg == 631808);
    assert(dp5_sd_arg(0x800000, 0, &arg) != 0);
    assert(dp5_sd_arg(0x100000000ULL, 1, &arg) != 0);
    assert(dp5_sd_csd_blocks(0, 0, 0, 1) == 0);
    assert(dp5_sd_csd_blocks(0, 8U << 8, 0, 0) == 0);
    puts("DP5 SD GEOMETRY PASS");
    return 0;
}
