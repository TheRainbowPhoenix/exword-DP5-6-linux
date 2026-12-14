// SPDX-License-Identifier: GPL-2.0-only
#include <linux/init.h>
#include <linux/module.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/mutex.h>
#include <linux/uaccess.h>
#include "dp5.h"
#include "ccomp_abi.h"
#define CCOMP_DMA_P2 0xacf60000UL
static DEFINE_MUTEX(writer);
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
	if (copy_from_user((void *)CCOMP_DMA_P2, data + sizeof(w), bytes))
		ret = -EFAULT;
	else
		ret = dp5_lcd_present(w.x, w.y, w.w, w.h);
	mutex_unlock(&writer);
	return ret ? ret : count;
}
static const struct file_operations ops = {
	.owner = THIS_MODULE, .open = display_open, .release = display_release,
	.write = display_write,
};
static struct miscdevice display = {
	.minor = MISC_DYNAMIC_MINOR, .name = "ccomp", .fops = &ops, .mode = 0600,
};
static int __init display_init(void)
{
	BUILD_BUG_ON(CCOMP_DMA_P2 + CC_W * CC_FRAG * 2 > 0xad000000UL);
	return misc_register(&display);
}
device_initcall(display_init);
