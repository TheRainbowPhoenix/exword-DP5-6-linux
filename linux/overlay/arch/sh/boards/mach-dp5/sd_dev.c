// SPDX-License-Identifier: GPL-2.0-only
/* DP5 SDHI PIO block adapter. Register protocol based on the pinned
 * ExQlem exword/test/sd.c. No NAND/NOR writes, no guessed clock/pin writes.
 * SDSC geometry and the write path require physical-device validation.
 * Writes are disabled unless explicitly enabled with dp5.sdwrite=1. */
#include <linux/bio.h>
#include <linux/backing-dev.h>
#include <linux/blkdev.h>
#include <linux/delay.h>
#include <linux/highmem.h>
#include <linux/init.h>
#include <linux/capability.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/mutex.h>
#include <linux/io.h>
#include <linux/kernel.h>
#include <linux/spinlock.h>
#include <linux/workqueue.h>
#include <asm/cacheflush.h>
#include "sd_geometry.h"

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
#define SD_NOWP 0x80
#define SD_ERROR 0x7f
#define SD_CMDTMO 0x40
#define SD_RESPEND 0x01
#define SD_ACCEND 0x04
#define SD_BRE 0x100
#define SD_BWE 0x200
#define SD_R1_ERROR 0xfdffe008U
#define SD_POLLS 10000

static bool enabled, write_enabled, writable, high_capacity;
static sector_t card_blocks;
static u32 card_rca;
static struct workqueue_struct *sd_wq;
static struct bio_list pending;
static DEFINE_SPINLOCK(sd_lock);
static void sd_worker(struct work_struct *work);
static DECLARE_WORK(sd_work, sd_worker);
static bool logged_multi_read, logged_multi_write, logged_write;

static int __init sd_param(char *arg)
{
    enabled = !strcmp(arg, "1");
    return 1;
}
__setup("dp5.sd=", sd_param);
static int __init sd_write_param(char *arg)
{
    write_enabled = !strcmp(arg, "1");
    return 1;
}
__setup("dp5.sdwrite=", sd_write_param);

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
    sd_wr(SD_INFO2, (u16)~(SD_ERROR | SD_BRE | SD_BWE));
    sd_wr(SD_ARG0, arg);
    sd_wr(SD_ARG1, arg >> 16);
    sd_wr(SD_CMD, cmd);
    return sd_wait(SD_INFO1, SD_RESPEND);
}
static int sd_r1(u16 cmd, u32 arg)
{
    int rc = sd_cmd(cmd, arg);
    return rc ? rc : (sd_rsp(0) & SD_R1_ERROR) ? -EIO : 0;
}
/* Wait for programming to complete and the card to return to TRAN.
 * Do not advertise a volatile write cache or acknowledge unfinished writes. */
static int sd_ready(void)
{
    unsigned i;
    for (i = 0; i < 500; i++) {
        int rc = sd_r1(13, card_rca);
        u32 status;
        if (rc) return rc;
        status = sd_rsp(0);
        if ((status & 0x1f00) == 0x0900) return 0;
        msleep(1);
    }
    return -ETIMEDOUT;
}
/* One bounded transfer per single-page bvec (normally eight sectors).
 * PIO waits never hold a kmap_local mapping. No allocation proportional
 * to transfer size; one 512-byte bounce buffer on the worker stack. */
static int sd_transfer(sector_t lba, struct bio_vec *bv, bool write)
{
    u32 arg;
    unsigned b, i, blocks = bv->bv_len >> 9;
    u16 event = write ? SD_BWE : SD_BRE;
    u16 command;
    int rc;
    u8 buf[512], *mapped;
    if (!blocks || (bv->bv_len & 511) || blocks > 32 ||
        dp5_sd_arg(lba, high_capacity, &arg))
        return -EINVAL;
    if (write && (!writable || !(sd_rd(SD_INFO1) & SD_NOWP)))
        return -EROFS;
    command = write ? (blocks > 1 ? 25 | 0x800 | 0x2000 : 24 | 0x800) :
                      (blocks > 1 ? 18 | 0x800 | 0x1000 | 0x2000 : 17 | 0x800 | 0x1000);
    sd_wr(SD_SIZE, 512);
    sd_wr(SD_SECCNT, blocks);
    rc = sd_r1(command, arg);
    if (rc) goto abort;
    for (b = 0; b < blocks; b++) {
        rc = sd_wait(SD_INFO2, event);
        if (rc) goto abort;
        sd_wr(SD_INFO2, (u16)~event);
        if (write) {
            mapped = bvec_kmap_local(bv);
            memcpy(buf, mapped + b*512, sizeof(buf));
            kunmap_local(mapped);
            for (i = 0; i < 512; i += 2)
                sd_wr(SD_BUF, ((u16)buf[i] << 8) | buf[i+1]);
        } else {
            for (i = 0; i < 512; i += 2) {
                u16 word = sd_rd(SD_BUF);
                buf[i] = word >> 8;
                buf[i+1] = word;
            }
            mapped = bvec_kmap_local(bv);
            memcpy(mapped + b*512, buf, sizeof(buf));
            kunmap_local(mapped);
        }
        cond_resched();
    }
    rc = sd_wait(SD_INFO1, SD_ACCEND);
    if (rc) goto abort;
    if (blocks > 1) {
        rc = sd_r1(12, 0);
        if (rc) goto abort;
    }
    if (write) {
        rc = sd_ready();
        if (rc) goto abort;
        if (!logged_write) {
            logged_write = true;
            pr_info("dp5sd: write complete\n");
        }
        if (blocks > 1 && !logged_multi_write) {
            logged_multi_write = true;
            pr_info("dp5sd: CMD25 multi-write complete\n");
        }
    } else if (blocks > 1 && !logged_multi_read) {
        logged_multi_read = true;
        pr_info("dp5sd: CMD18 multi-read complete\n");
    }
    if (!write) flush_dcache_page(bv->bv_page);
    return 0;
abort:
    /* Best effort recovery of the controller/card, never report success. */
    sd_cmd(12, 0);
    if (!write) flush_dcache_page(bv->bv_page);
    return rc;
}

static int sd_identify(void)
{
    unsigned i;
    u32 ocr = 0, r1, r2, r3;
    sd_u64 blocks;
    bool v2;
    int rc;
    if (!(sd_rd(SD_INFO1) & SD_PRESENT))
        return -ENOMEDIUM;
    if (sd_cmd(0, 0)) return -EIO;
    rc = sd_cmd(8, 0x1aa);
    v2 = !rc && (sd_rsp(0) & 0xfff) == 0x1aa;
    /* Legacy SDSC may time out on CMD8. Reject other errors or bad echo. */
    if (!v2 && !(rc && (sd_rd(SD_INFO2) & SD_CMDTMO)))
        return -ENODEV;
    for (i = 0; i < 100; i++) {
        rc = sd_cmd(41 | 0x40, 0x00ff8000 | (v2 ? 0x40000000 : 0));
        if (rc) return rc;
        ocr = sd_rsp(0);
        if (ocr & 0x80000000) break;
        msleep(10);
    }
    if (!(ocr & 0x80000000)) return -ETIMEDOUT;
    high_capacity = !!(ocr & 0x40000000);
    if (high_capacity && !v2) return -EINVAL;
    if (sd_cmd(2, 0) || sd_cmd(3, 0)) return -EIO;
    card_rca = sd_rsp(0) & 0xffff0000;
    if (!card_rca || sd_cmd(9, card_rca)) return -EIO;
    r1 = sd_rsp(1); r2 = sd_rsp(2); r3 = sd_rsp(3);
    blocks = dp5_sd_csd_blocks(r1, r2, r3, high_capacity);
    if (!blocks || blocks > 0x100000000ULL ||
        (!high_capacity && blocks > (0x100000000ULL >> 9)))
        return -EINVAL;
    card_blocks = blocks;
    if (sd_r1(7, card_rca)) return -EIO;
    if (!high_capacity && sd_r1(16, 512)) return -EIO;
    writable = write_enabled && (sd_rd(SD_INFO1) & SD_NOWP);
    return 0;
}

static void sd_worker(struct work_struct *work)
{
    for (;;) {
        struct bio *bio;
        struct bvec_iter iter;
        struct bio_vec bv;
        sector_t lba;
        unsigned long flags;
        int rc = 0;
        spin_lock_irqsave(&sd_lock, flags);
        bio = bio_list_pop(&pending);
        spin_unlock_irqrestore(&sd_lock, flags);
        if (!bio) return;
        lba = bio->bi_iter.bi_sector;
        if (bio_op(bio) == REQ_OP_FLUSH) {
            rc = writable ? sd_ready() : 0;
        } else {
            bio_for_each_segment(bv, bio, iter) {
                rc = sd_transfer(lba, &bv, bio_op(bio) == REQ_OP_WRITE);
                if (rc) break;
                lba += bv.bv_len >> 9;
            }
        }
        if (rc) bio_io_error(bio); else bio_endio(bio);
        cond_resched();
    }
}
static void sd_submit(struct bio *bio)
{
    sector_t sector = bio->bi_iter.bi_sector;
    unsigned long flags;
    unsigned op = bio_op(bio);
    if ((op != REQ_OP_READ && op != REQ_OP_WRITE && op != REQ_OP_FLUSH) ||
        (op == REQ_OP_WRITE && !writable) ||
        sector > card_blocks || bio_sectors(bio) > card_blocks - sector) {
        bio_io_error(bio);
        return;
    }
    /* No GFP_ATOMIC per-bio allocation. The workqueue rescuer can make
     * progress when reclaim is waiting for executable pages from SD. */
    spin_lock_irqsave(&sd_lock, flags);
    bio_list_add(&pending, bio);
    spin_unlock_irqrestore(&sd_lock, flags);
    queue_work(sd_wq, &sd_work);
}
static const struct block_device_operations sd_ops = {
    .submit_bio = sd_submit,
};

static int dp5_sd_register(void)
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
    bio_list_init(&pending);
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
    set_disk_ro(disk, !writable);
    rc = add_disk(disk);
    if (!rc) {
#ifdef CONFIG_SH_DP5_LOWRAM
        /* Default 128 KiB speculative file readahead per mapping is
         * excessive when several ELF images fault concurrently. */
        WRITE_ONCE(disk->bdi->ra_pages, 4);
        pr_info("dp5sd: lowram readahead %lu KiB\n",
                disk->bdi->ra_pages << (PAGE_SHIFT-10));
#endif
        pr_info("dp5sd: %s %s, %llu sectors\n",
                writable ? "read-write" : "read-only",
                high_capacity ? "SDHC" : "SDSC",
                (unsigned long long)card_blocks);
        return 0;
    }
    put_disk(disk);
unregister:
    unregister_blkdev(major, "dp5sd");
free_wq:
    destroy_workqueue(sd_wq);
    return rc;
}
/* At 4 MiB add_disk() scans the MBR while init memory is still reserved.
 * Only create this tiny control node during initcalls. PID 1 opens it
 * after free_initmem(), before it needs /dev/dp5sd1. The operation is
 * serialized and idempotent, and cannot be triggered by an unprivileged user. */
#ifdef CONFIG_SH_DP5_LOWRAM
static DEFINE_MUTEX(sd_start_lock);
static bool sd_started;
static int sd_ctl_open(struct inode *inode, struct file *file)
{
    int rc = 0;
    if (!capable(CAP_SYS_ADMIN))
        return -EPERM;
    mutex_lock(&sd_start_lock);
    if (!sd_started) {
        rc = dp5_sd_register();
        if (!rc)
            sd_started = true;
    }
    mutex_unlock(&sd_start_lock);
    return rc;
}
static const struct file_operations sd_ctl_ops = {
    .open = sd_ctl_open,
};
static struct miscdevice sd_ctl = {
    .minor = MISC_DYNAMIC_MINOR,
    .name = "dp5sdctl",
    .fops = &sd_ctl_ops,
    .mode = 0600,
};
#endif
static int __init dp5_sd_init(void)
{
#ifdef CONFIG_SH_DP5_LOWRAM
    if (!enabled)
        return 0;
    pr_info("dp5sd: registration deferred until PID 1\n");
    return misc_register(&sd_ctl);
#else
    return dp5_sd_register();
#endif
}
device_initcall(dp5_sd_init);
