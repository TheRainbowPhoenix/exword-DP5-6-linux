// SPDX-License-Identifier: GPL-2.0-only
/* DP5 SDHI read-only PIO block adapter, derived from the register protocol
 * exercised by ExQlem exword/test/sd.c at 062d0d01e5801755dcc090dcc93b2aa198ca5eee.
 * SDHC/SDXC only. Requires firmware-initialised controller clock/pins;
 * no guessed clock/pin writes. Physical DP5 operation is unverified.
 */
#include <linux/bio.h>
#include <linux/blkdev.h>
#include <linux/delay.h>
#include <linux/highmem.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/workqueue.h>
#include <asm/cacheflush.h>

#define SDHI ((u8 __iomem *)0xa4cf0000UL)
#define SD_CMD 0x00
#define SD_ARG0 0x04
#define SD_ARG1 0x06
#define SD_SECCNT 0x0a
#define SD_RSP 0x0c
#define SD_INFO1 0x1c
#define SD_INFO2 0x1e
#define SD_SIZE 0x26
#define SD_BUF 0x30
#define SD_PRESENT 0x20
#define SD_ERROR 0x7f
#define SD_RESPEND 0x01
#define SD_ACCEND 0x04
#define SD_BRE 0x100
#define SD_POLLS 10000

static bool enabled;
static sector_t card_blocks;
static struct workqueue_struct *sd_wq;
struct sd_io {
    struct work_struct work;
    struct bio *bio;
};
static int __init sd_param(char *arg)
{
    enabled = !strcmp(arg, "1");
    return 1;
}
__setup("dp5.sd=", sd_param);

static u16 sd_rd(unsigned off)
{
    return __raw_readw(SDHI + off);
}
static void sd_wr(unsigned off, u16 value)
{
    __raw_writew(value, SDHI + off);
}
static u32 sd_rsp(unsigned i)
{
    return sd_rd(SD_RSP + 4*i) | (u32)sd_rd(SD_RSP + 4*i + 2) << 16;
}
/* Poll in worker/process context, not with IRQs disabled. */
static int sd_wait(unsigned reg, u16 mask)
{
    unsigned i;
    for (i = 0; i < SD_POLLS; i++) {
        if (!(sd_rd(SD_INFO1) & SD_PRESENT))
            return -ENOMEDIUM;
        if (sd_rd(SD_INFO2) & SD_ERROR)
            return -EIO;
        if (sd_rd(reg) & mask)
            return 0;
        udelay(10);
        if (!(i & 255))
            cond_resched();
    }
    return -ETIMEDOUT;
}
static int sd_cmd(u16 cmd, u32 arg)
{
    sd_wr(SD_INFO1, (u16)~(SD_RESPEND | SD_ACCEND));
    sd_wr(SD_INFO2, (u16)~(SD_ERROR | SD_BRE));
    sd_wr(SD_ARG0, arg);
    sd_wr(SD_ARG1, arg >> 16);
    sd_wr(SD_CMD, cmd);
    return sd_wait(SD_INFO1, SD_RESPEND);
}
static int sd_read_sector(u32 lba, u8 *out)
{
    unsigned i;
    int rc;
    sd_wr(SD_SIZE, 512);
    sd_wr(SD_SECCNT, 1);
    rc = sd_cmd(17 | 0x800 | 0x1000, lba);
    if (rc) return rc;
    rc = sd_wait(SD_INFO2, SD_BRE);
    if (rc) return rc;
    sd_wr(SD_INFO2, (u16)~SD_BRE);
    for (i = 0; i < 256; i++) {
        u16 word = sd_rd(SD_BUF);
        *out++ = word >> 8;
        *out++ = word;
    }
    return sd_wait(SD_INFO1, SD_ACCEND);
}

static int sd_identify(void)
{
    unsigned i;
    u32 ocr = 0, rca, w, csize;
    int rc;
    if (!(sd_rd(SD_INFO1) & SD_PRESENT))
        return -ENOMEDIUM;
    if (sd_cmd(0, 0) || sd_cmd(8, 0x1aa) ||
        (sd_rsp(0) & 0xfff) != 0x1aa)
        return -ENODEV;
    for (i = 0; i < 100; i++) {
        rc = sd_cmd(41 | 0x40, 0x40ff8000);
        if (rc) return rc;
        ocr = sd_rsp(0);
        if (ocr & 0x80000000) break;
        msleep(10);
    }
    if ((ocr & 0xc0000000) != 0xc0000000)
        return -EOPNOTSUPP; /* no SDSC byte addressing */
    if (sd_cmd(2, 0) || sd_cmd(3, 0))
        return -EIO;
    rca = sd_rsp(0) & 0xffff0000;
    if (!rca || sd_cmd(9, rca))
        return -EIO;
    /* TMIO response layout (CSD >> 8), verified by ExQlem's SD test. */
    w = sd_rsp(1);
    csize = (((w >> 24) & 0x3f) << 16) | (((w >> 16) & 0xff) << 8) | ((w >> 8) & 0xff);
    card_blocks = ((sector_t)csize + 1) * 1024;
    if (!card_blocks || card_blocks > U32_MAX || sd_cmd(7, rca))
        return -EIO;
    return 0;
}

static void sd_worker(struct work_struct *work)
{
    struct sd_io *io = container_of(work, struct sd_io, work);
    struct bio *bio = io->bio;
    struct bvec_iter iter;
    struct bio_vec bv;
    sector_t lba = bio->bi_iter.bi_sector;
    int rc = 0;
    bio_for_each_segment(bv, bio, iter) {
        u8 *dst;
        unsigned i;
        /* Poll in process context, then copy each sector into the mapped page. */
        if (bv.bv_len & 511) { rc = -EINVAL; break; }
        for (i = 0; i < bv.bv_len; i += 512) {
            u8 buf[512];
            rc = sd_read_sector((u32)lba++, buf);
            if (rc) break;
            dst = bvec_kmap_local(&bv);
            memcpy(dst + i, buf, sizeof(buf));
            kunmap_local(dst);
        }
        /* SH4 has cache aliases; executable mmap must see PIO writes. */
        flush_dcache_page(bv.bv_page);
        if (rc) break;
    }
    if (rc) bio_io_error(bio); else bio_endio(bio);
    kfree(io);
}

static void sd_submit(struct bio *bio)
{
    struct sd_io *io;
    sector_t sector = bio->bi_iter.bi_sector;
    if (bio_op(bio) != REQ_OP_READ || sector > card_blocks ||
        bio_sectors(bio) > card_blocks - sector) {
        bio_io_error(bio);
        return;
    }
    io = kmalloc(sizeof(*io), GFP_ATOMIC);
    if (!io) { bio_io_error(bio); return; }
    io->bio = bio;
    INIT_WORK(&io->work, sd_worker);
    queue_work(sd_wq, &io->work);
}

static const struct block_device_operations sd_ops = {
    .submit_bio = sd_submit,
};

static int __init dp5_sd_init(void)
{
    struct queue_limits limits = {
        .logical_block_size = 512,
        .physical_block_size = 512,
        .max_hw_sectors = 32,
    };
    struct gendisk *disk;
    int major, rc;
    if (!enabled) return 0;
    rc = sd_identify();
    if (rc) {
        pr_warn("dp5sd: card/controller init failed %d\n", rc);
        return rc;
    }
    sd_wq = alloc_ordered_workqueue("dp5sd", WQ_MEM_RECLAIM);
    if (!sd_wq) return -ENOMEM;
    major = register_blkdev(0, "dp5sd");
    if (major < 0) { rc = major; goto free_wq; }
    disk = blk_alloc_disk(&limits, NUMA_NO_NODE);
    if (IS_ERR(disk)) { rc = PTR_ERR(disk); goto unregister; }
    disk->major = major;
    disk->first_minor = 0;
    disk->minors = 16;
    disk->fops = &sd_ops;
    strscpy(disk->disk_name, "dp5sd", DISK_NAME_LEN);
    set_capacity(disk, card_blocks);
    set_disk_ro(disk, true);
    rc = add_disk(disk);
    if (!rc) {
        pr_info("dp5sd: read-only SDHC, %llu sectors\n", (unsigned long long)card_blocks);
        return 0;
    }
    put_disk(disk);
unregister:
    unregister_blkdev(major, "dp5sd");
free_wq:
    destroy_workqueue(sd_wq);
    return rc;
}
device_initcall(dp5_sd_init);
