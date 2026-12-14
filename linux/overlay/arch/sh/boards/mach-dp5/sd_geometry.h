/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef DP5_SD_GEOMETRY_H
#define DP5_SD_GEOMETRY_H
#ifdef __KERNEL__
#include <linux/types.h>
typedef u32 sd_u32;
typedef u64 sd_u64;
#else
#include <stdint.h>
typedef uint32_t sd_u32;
typedef uint64_t sd_u64;
#endif
/* TMIO exposes the 128-bit CSD shifted right eight bits (CRC dropped).
 * Return sectors of 512 bytes, or zero for an unsupported/inconsistent CSD. */
static inline sd_u64 dp5_sd_csd_blocks(sd_u32 r1, sd_u32 r2, sd_u32 r3,
                                      int high_capacity)
{
    unsigned structure = (r3 >> 22) & 3;
    if (structure == 1 && high_capacity) {
        sd_u32 size = (r1 >> 8) & 0x3fffff;
        return ((sd_u64)size + 1) << 10;
    }
    if (structure == 0 && !high_capacity) {
        unsigned read_len = (r2 >> 8) & 15;
        unsigned size = ((r2 & 3) << 10) | (r1 >> 22);
        unsigned mult = (r1 >> 7) & 7;
        if (read_len < 9 || read_len > 11)
            return 0;
        return ((sd_u64)size + 1) << (read_len + mult + 2 - 9);
    }
    return 0;
}
static inline int dp5_sd_arg(sd_u64 lba, int high_capacity, sd_u32 *arg)
{
    if (high_capacity) {
        if (lba > 0xffffffffULL) return -1;
        *arg = (sd_u32)lba;
    } else {
        if (lba > (0xffffffffULL >> 9)) return -1;
        *arg = (sd_u32)(lba << 9);
    }
    return 0;
}
#endif
