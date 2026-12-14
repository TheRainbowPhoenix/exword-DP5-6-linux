// SPDX-License-Identifier: GPL-2.0-only
/* Experimental read-only adapter for an explicitly verified DP5 NOR window.
 * No firmware calls, write/erase commands, autodetection or default address.
 */
#include <linux/bio.h>
#include <linux/blkdev.h>
#include <linux/highmem.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/kernel.h>
#include <linux/slab.h>
#include <asm/cacheflush.h>
#include "fugue_map.h"

#define DP5_ROM_BYTES 0x02000000u
static unsigned int flash_base, flash_sectors;
static void __iomem *flash;
static struct dp5_fugue map;
static unsigned int partition_start, partition_blocks;

static int __init select_window(char *str, unsigned lo, unsigned hi)
{
    int base, sectors;
    if (get_option(&str, &base) != 2 || get_option(&str, &sectors) != 1 ||
        *str || base < 0 || (base & (FG_SECTOR - 1)) ||
        sectors <= 0 || sectors > FG_MAX_SECTORS ||
        (unsigned)base < lo || (unsigned)base >= hi ||
        (unsigned)sectors > (hi - (unsigned)base) / FG_SECTOR) {
        flash_sectors = 0;
        pr_warn("dp5fugue: invalid dp5.fugue=<physical base>,<sectors>\n");
        return 1;
    }
    flash_base = base;
    flash_sectors = sectors;
    return 1;
}
static int __init fugue_param(char *str)
{
    return select_window(str, 0, DP5_ROM_BYTES);
}
__setup("dp5.fugue=", fugue_param);
#ifdef CONFIG_SH_DP5_EXQLEM
/* ExQlem-only synthetic storage fixture. This window is outside the 8 MiB
 * Linux memory and compressed-loader staging, and is never enabled on HW.
 * It tests block/filesystem/ELF loading without pretending to test NAND/SD.
 */
static int __init fixture_param(char *str)
{
    return select_window(str, 0x0cc00000u, 0x0cf00000u);
}
__setup("dp5.fugue_fixture=", fixture_param);
#endif

static int nor_read(void *ctx, unsigned off, void *dst, unsigned len)
{
    unsigned char *out = dst;
    unsigned total = flash_sectors * FG_SECTOR;
    if (off > total || len > total - off)
        return -EIO;
    /* Byte reads preserve the on-flash byte order; never program NOR. */
    while (len--)
        *out++ = readb((u8 __iomem *)ctx + off++);
    return 0;
}

static void fugue_submit(struct bio *bio)
{
    sector_t sector = bio->bi_iter.bi_sector;
    unsigned count = bio_sectors(bio);
    struct bio_vec bv;
    struct bvec_iter iter;
    unsigned off;
    if (bio_op(bio) != REQ_OP_READ || sector > partition_blocks ||
        count > partition_blocks - sector) {
        bio_io_error(bio);
        return;
    }
    off = (partition_start + (unsigned)sector) * FG_BLOCK;
    bio_for_each_segment(bv, bio, iter) {
        void *dst = bvec_kmap_local(&bv);
        int rc = fg_read(&map, off, dst, bv.bv_len);
        kunmap_local(dst);
        flush_dcache_page(bv.bv_page);
        if (rc) {
            bio_io_error(bio);
            return;
        }
        off += bv.bv_len;
    }
    bio_endio(bio);
}

static const struct block_device_operations fugue_ops = {
    .submit_bio = fugue_submit,
};

static int __init fugue_init(void)
{
    struct queue_limits limits = {
        .logical_block_size = FG_BLOCK,
        .physical_block_size = FG_PAGE,
        .max_hw_sectors = 128,
        .features = BLK_FEAT_SYNCHRONOUS,
    };
    struct gendisk *disk;
    int major, rc = -ENOMEM;
    if (!flash_sectors)
        return 0;
    flash = ioremap(flash_base, flash_sectors * FG_SECTOR);
    if (!flash)
        return -ENOMEM;
    map.loc = kcalloc(flash_sectors * FG_SLOTS, sizeof(*map.loc), GFP_KERNEL);
    if (!map.loc)
        goto unmap;
    map.ctx = flash;
    map.read = nor_read;
    map.sectors = flash_sectors;
    if (fg_scan(&map) || fg_partition(&map, &partition_start, &partition_blocks)) {
        pr_warn("dp5fugue: no valid FAT12/16 volume at selected window\n");
        rc = -ENODEV;
        goto free_map;
    }
    major = register_blkdev(0, "dp5fugue");
    if (major < 0) {
        rc = major;
        goto free_map;
    }
    disk = blk_alloc_disk(&limits, NUMA_NO_NODE);
    if (IS_ERR(disk)) {
        rc = PTR_ERR(disk);
        goto unregister;
    }
    disk->major = major;
    disk->first_minor = 0;
    disk->minors = 1;
    disk->flags |= GENHD_FL_NO_PART;
    disk->fops = &fugue_ops;
    strscpy(disk->disk_name, "dp5fugue", DISK_NAME_LEN);
    set_capacity(disk, partition_blocks);
    set_disk_ro(disk, true);
    rc = add_disk(disk);
    if (!rc) {
        pr_info("dp5fugue: read-only FAT, %u blocks, %u live clusters, %zu map bytes\n",
                partition_blocks, map.live,
                flash_sectors * FG_SLOTS * sizeof(*map.loc));
        return 0;
    }
    put_disk(disk);
unregister:
    unregister_blkdev(major, "dp5fugue");
free_map:
    kfree(map.loc);
unmap:
    iounmap(flash);
    return rc;
}
device_initcall(fugue_init);
