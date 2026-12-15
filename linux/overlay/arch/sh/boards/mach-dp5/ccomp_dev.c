// SPDX-License-Identifier: GPL-2.0-only
#include <linux/init.h>
#include <linux/module.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/mutex.h>
#include <linux/uaccess.h>
#include <linux/delay.h>
#include <linux/io.h>
#include "dp5.h"
#include "ccomp_abi.h"
static DEFINE_MUTEX(writer);
/* Emulator-proven register map; physical calibration/pin setup must be
 * verified separately before enabling ccomp_dev.touch=1 on hardware. */
static bool touch_enabled = IS_ENABLED(CONFIG_SH_DP5_EXQLEM);
#ifdef CONFIG_SH_DP5_EXQLEM
static bool touch_ioctl_seen, touch_pen_seen, touch_sample_seen, touch_error_seen;
#endif
module_param_named(touch, touch_enabled, bool, 0);
#define TI_REG(n) ((void __iomem *)(0xa4470000UL + (n)))
#define TI_DATA 0
#define TI_CTRL 4
#define TI_STATUS 8
#define TI_INT 12
#define TI_LOW 16
#define TI_HIGH 20
#define TI_WAIT 2
#define TI_DTE 1
#define TI_NACK 4
#define TI_BUSY 16
static void ti_write(unsigned int reg, u8 value)
{
	__raw_writeb(value, TI_REG(reg));
}
static u8 ti_read(unsigned int reg)
{
	return __raw_readb(TI_REG(reg));
}
static int ti_wait(u8 mask, u8 value)
{
	unsigned int i;
	for (i = 0; i < 2000; i++) {
		u8 status = ti_read(TI_STATUS);
		if (status & TI_NACK)
			return -EIO;
		if ((status & mask) == value)
			return 0;
		udelay(5);
	}
	return -ETIMEDOUT;
}
/* SH7305 I2C converter at 0x48: write channel command, then read
 * two big-endian bytes. WAIT is acknowledged only after queuing the
 * next operation. All polling is bounded, including lost ACK. */
static int ti_sample(u8 command, unsigned short *raw)
{
	u8 hi, lo;
	int rc;
#define TI_CHECK(mask, value) do { rc = ti_wait(mask, value); if (rc) goto reset; } while (0)
	ti_write(TI_CTRL, 0);
	ti_write(TI_LOW, 0x29);
	ti_write(TI_HIGH, 0x22);
	ti_write(TI_INT, TI_WAIT | TI_DTE);
	ti_write(TI_CTRL, 0x94);
	TI_CHECK(TI_DTE, TI_DTE);
	ti_write(TI_DATA, 0x90);
	TI_CHECK(TI_WAIT, TI_WAIT);
	ti_write(TI_DATA, command);
	ti_write(TI_STATUS, 0);
	TI_CHECK(TI_WAIT, TI_WAIT);
	ti_write(TI_CTRL, 0x90);
	ti_write(TI_STATUS, 0);
	TI_CHECK(TI_BUSY, 0);
	ti_write(TI_CTRL, 0x94);
	TI_CHECK(TI_DTE, TI_DTE);
	ti_write(TI_DATA, 0x91);
	TI_CHECK(TI_WAIT, TI_WAIT);
	ti_write(TI_CTRL, 0x81);
	ti_write(TI_STATUS, 0);
	TI_CHECK(TI_WAIT, TI_WAIT);
	ti_write(TI_STATUS, 0);
	TI_CHECK(TI_DTE, TI_DTE);
	hi = ti_read(TI_DATA);
	TI_CHECK(TI_WAIT, TI_WAIT);
	ti_write(TI_CTRL, 0xc0);
	ti_write(TI_STATUS, 0);
	TI_CHECK(TI_DTE, TI_DTE);
	lo = ti_read(TI_DATA);
	TI_CHECK(TI_BUSY, 0);
	*raw = ((hi << 8) | lo) >> 4;
	rc = 0;
reset:
	ti_write(TI_CTRL, 0);
	return rc;
#undef TI_CHECK
}
static long display_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct cc_touch sample = {0};
	unsigned short x, y;
	int rc = 0;
#ifdef CONFIG_SH_DP5_EXQLEM
	if (!touch_ioctl_seen) {
		touch_ioctl_seen = true;
		pr_info("dp5touch: ioctl=%x expected=%lx enabled=%d\n",
			cmd, (unsigned long)CC_GET_TOUCH, touch_enabled);
	}
#endif
	if (cmd != CC_GET_TOUCH || !touch_enabled)
		return -ENOTTY;
	/* Main panel pen-low, independent of LCD RS (PORTR bit 4). */
	if (__raw_readb((void __iomem *)DP5_PORTR) & 0x20)
		goto done;
#ifdef CONFIG_SH_DP5_EXQLEM
	if (!touch_pen_seen) {
		touch_pen_seen = true;
		pr_info("dp5touch: pen down\n");
	}
#endif
	if (mutex_lock_interruptible(&writer))
		return -ERESTARTSYS;
	rc = ti_sample(0xc4, &x);
	if (!rc)
		rc = ti_sample(0xd4, &y);
	mutex_unlock(&writer);
	if (rc) {
#ifdef CONFIG_SH_DP5_EXQLEM
		if (!touch_error_seen) {
			touch_error_seen = true;
			pr_info("dp5touch: converter error=%d\n", rc);
		}
#endif
		return rc;
	}
	if (!(__raw_readb((void __iomem *)DP5_PORTR) & 0x20)) {
		/* ExQlem calibration: raw = base + pixel * divisor / 256. */
		sample.x = clamp_t(int, ((int)x - 0x7e) * 256 / 0x689, 0, CC_W-1);
		sample.y = clamp_t(int, ((int)y - 0xe9) * 256 / 0xb17, 0, CC_H-1);
		sample.down = 1;
#ifdef CONFIG_SH_DP5_EXQLEM
		if (!touch_sample_seen) {
			touch_sample_seen = true;
			pr_info("dp5touch: raw=%u,%u pixel=%u,%u\n",
				x, y, sample.x, sample.y);
		}
#endif
	}
done:
	return copy_to_user((void __user *)arg, &sample, sizeof(sample)) ? -EFAULT : 0;
}
static int display_open(struct inode *inode, struct file *file)
{
	int ret = nonseekable_open(inode, file);
	return ret ? ret : dp5_lcd_claim();
}
static int display_release(struct inode *inode, struct file *file)
{
	dp5_lcd_release();
	return 0;
}
static ssize_t display_write(struct file *file, const char __user *data,
			     size_t count, loff_t *pos)
{
	struct cc_window w;
	size_t bytes;
	int ret;
	if (count < sizeof(w) || copy_from_user(&w, data, sizeof(w)))
		return -EFAULT;
	if (!w.w || !w.h || w.h > CC_FRAG ||
	    w.x >= CC_W || w.y >= CC_H || w.w > CC_W - w.x ||
	    w.h > CC_H - w.y || ((w.x | w.w) & 15))
		return -EINVAL;
	bytes = (size_t)w.w * w.h * 2;
	if (count != sizeof(w) + bytes)
		return -EINVAL;
	if (mutex_lock_interruptible(&writer))
		return -ERESTARTSYS;
	if (copy_from_user((void *)DP5_CCOMP_DMA_P2, data + sizeof(w), bytes))
		ret = -EFAULT;
	else
		ret = dp5_lcd_present(w.x, w.y, w.w, w.h);
	mutex_unlock(&writer);
	return ret ? ret : count;
}
static const struct file_operations ops = {
	.owner = THIS_MODULE, .open = display_open, .release = display_release,
	.write = display_write, .unlocked_ioctl = display_ioctl,
};
static struct miscdevice display = {
	.minor = MISC_DYNAMIC_MINOR, .name = "ccomp", .fops = &ops, .mode = 0600,
};
static int __init display_init(void)
{
	BUILD_BUG_ON(DP5_CCOMP_DMA_PHYS + DP5_CCOMP_DMA_RESERVE > DP5_CCOMP_DMA_LIMIT);
	if (touch_enabled) {
		/* Stock ROM leaves pen IRQ0 (INTEVT 0x600) unmasked.
		 * Linux intentionally polls the converter, and registers no
		 * external IRQ0 handler. A held pen otherwise continuously
		 * interrupts the CPU, starving TMU and the polling loop.
		 * INTMSK0 (write-one-to-set), bit 7: mask IRQ0 only.
		 * Do not change the GPIO level or other interrupt sources. */
		__raw_writeb(0x80, (void __iomem *)0xa4140044UL);
		pr_info("dp5touch: masked firmware pen IRQ0 for polling\n");
	}
	return misc_register(&display);
}
device_initcall(display_init);
