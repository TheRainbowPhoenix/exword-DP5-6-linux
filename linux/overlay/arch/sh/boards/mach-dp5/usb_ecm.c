// SPDX-License-Identifier: GPL-2.0-only
/*
 * Experimental ExQlem SH7305 USB function-side CDC ECM Ethernet.
 * Direct, polled PIO (no USB host controller, DMA or invented IRQ mapping).
 * The high-speed FIFO behavior is based on ExQlem hw/sh4/exword.c at
 * 2f57ae77b839ddbade4ef835fe96b454b4d62e8e and exword/test/usb.c.
 * Not a general-purpose UDC or validated real-hardware driver.
 */
#include <linux/init.h>
#include <linux/capability.h>
#include <linux/miscdevice.h>
#include <linux/mutex.h>
#include <linux/io.h>
#include <linux/netdevice.h>
#include <linux/etherdevice.h>
#include <linux/skbuff.h>
#include <linux/spinlock.h>
#include <linux/timer.h>
#include <linux/jiffies.h>

#define USB_BASE 0xa4d80000UL
#define SYSCFG 0x00
#define BUSWAIT 0x02
#define CFIFO 0x14
#define D0FIFO 0x18
#define D1FIFO 0x1c
#define CFIFOSEL 0x20
#define CFIFOCTR 0x22
#define D0FIFOSEL 0x28
#define D0FIFOCTR 0x2a
#define D1FIFOSEL 0x2c
#define D1FIFOCTR 0x2e
#define INTENB0 0x30
#define INTENB1 0x32
#define BRDYENB 0x36
#define NRDYENB 0x38
#define BEMPENB 0x3a
#define INTSTS0 0x40
#define BRDYSTS 0x46
#define BEMPSTS 0x4a
#define USBREQ 0x54
#define USBVAL 0x56
#define USBINDX 0x58
#define USBLENG 0x5a
#define DCPMAXP 0x5e
#define DCPCTR 0x60
#define PIPESEL 0x64
#define PIPECFG 0x68
#define PIPEBUF 0x6a
#define PIPEMAXP 0x6c
#define PIPECTR(p) (0x70 + 2 * ((p) - 1))
#define VBUS 0x0080
#define DVST 0x1000
#define CTRT 0x0800
#define VALID 0x0008
#define BVAL 0x8000
#define BCLR 0x4000
#define FRDY 0x2000
#define MPS 512
#define RX_PIPE 1
#define TX_PIPE 2
#define RX_BIT BIT(RX_PIPE)
#define TX_BIT BIT(TX_PIPE)

static inline u16 ur(unsigned int off)
{
	return __raw_readw((void __iomem *)(USB_BASE + off));
}
static inline void uw(unsigned int off, u16 value)
{
	__raw_writew(value, (void __iomem *)(USB_BASE + off));
}
static inline u8 fifo_read(unsigned int off)
{
	return __raw_readb((void __iomem *)(USB_BASE + off));
}
static inline void fifo_write(unsigned int off, u8 value)
{
	__raw_writeb(value, (void __iomem *)(USB_BASE + off));
}

/* Linux USB Ethernet gadget test VID/PID; not a new hardware assignment.
 * The control interface has the optional notification endpoint omitted.
 * Data alt0 has no endpoints; alt1 is 512-byte bulk IN/OUT (HS). */
static const u8 device[] = {
	18, 1, 0, 2, 0, 0, 0, 64, 0x25, 0x05, 0xa1, 0xa4,
	0, 1, 1, 2, 0, 1,
};
static const u8 config[] = {
	9, 2, 73, 0, 2, 1, 0, 0xc0, 1,
	9, 4, 0, 0, 0, 2, 6, 0, 0,
	5, 0x24, 0, 0x10, 0x01,		/* CDC header */
	5, 0x24, 6, 0, 1,			/* union */
	13, 0x24, 0x0f, 3, 0, 0, 0, 0, 0xea, 5, 0, 0, 0,
	9, 4, 1, 0, 0, 0x0a, 0, 0, 0,
	9, 4, 1, 1, 2, 0x0a, 0, 0, 0,
	7, 5, 0x02, 2, 0, 2, 0,
	7, 5, 0x81, 2, 0, 2, 0,
};
/* iMACAddress is the HOST-facing MAC, distinct from Linux usb0. */
static const u8 local_mac[ETH_ALEN] = { 2, 0, 0, 0, 0x77, 2 };
static const u8 lang[] = {4, 3, 9, 4};
static const char * const strings[] = {
	NULL, "ExQlem", "DP5 Linux CDC Ethernet", "020000007701",
};

struct dp5_ecm {
	struct net_device *dev;
	struct timer_list poll;
	spinlock_t lock;
	u8 configured, alt;
	bool vbus, tx_busy;
	u8 frame[ETH_FRAME_LEN];
};
static struct dp5_ecm *ecm;
static bool usb_enabled = IS_ENABLED(CONFIG_SH_DP5_EXQLEM) && !IS_ENABLED(CONFIG_SH_DP5_STORAGE);
static int __init usb_param(char *arg)
{
	usb_enabled = !strcmp(arg, "1");
	return 1;
}
__setup("dp5.usbnet=", usb_param);

static void pipe_config(unsigned int pipe, u16 cfg, unsigned int buf)
{
	uw(PIPECTR(pipe), 0x0200);	/* NAK + ACLRM */
	uw(PIPECTR(pipe), 0);
	uw(PIPESEL, pipe);
	uw(PIPECFG, cfg);
	/* 2048-byte contiguous FIFO per pipe, no double buffer. */
	uw(PIPEBUF, (31 << 10) | buf);
	uw(PIPEMAXP, MPS);
	uw(PIPESEL, 0);
}

static void link_state(struct dp5_ecm *p, bool up)
{
	if (!up) {
		netif_stop_queue(p->dev);
		netif_carrier_off(p->dev);
		uw(PIPECTR(RX_PIPE), 0x0200);
		uw(PIPECTR(TX_PIPE), 0x0200);
		uw(PIPECTR(RX_PIPE), 0);
		uw(PIPECTR(TX_PIPE), 0);
		p->tx_busy = false;
		return;
	}
	uw(PIPECTR(RX_PIPE), 1);
	uw(PIPECTR(TX_PIPE), 1);
	netif_carrier_on(p->dev);
	if (netif_running(p->dev))
		netif_wake_queue(p->dev);
}

static void ctrl_in(const u8 *data, unsigned int size, unsigned int requested)
{
	unsigned int i, n = min(size, requested);

	uw(CFIFOSEL, 0x0120);
	/* EP0 is reset on SETUP, and has room for all descriptor packets. */
	for (i = 0; i < n; i++)
		fifo_write(CFIFO, data[i]);
	if ((n % 64) || n < requested)
		uw(CFIFOCTR, BVAL);
	uw(DCPCTR, 1 | 4);	/* BUF + CCPL; QEMU emits status after data */
}

static void setup_request(struct dp5_ecm *p)
{
	u16 req = ur(USBREQ), val = ur(USBVAL), idx = ur(USBINDX);
	u16 len = ur(USBLENG);
	u8 bm = req & 255, br = req >> 8;
	u8 reply[64] = {0};
	unsigned int type = val >> 8, id = val & 255, i, n;

	uw(INTSTS0, (u16)~(VALID | CTRT));
	if (bm == 0x80 && br == 6) {
		if (type == 1 && !id) {
			ctrl_in(device, sizeof(device), len);
			return;
		}
		if (type == 2 && !id) {
			ctrl_in(config, sizeof(config), len);
			return;
		}
		if (type == 3 && !id) {
			ctrl_in(lang, sizeof(lang), len);
			return;
		}
		if (type == 3 && id < ARRAY_SIZE(strings) && strings[id]) {
			n = strlen(strings[id]);
			reply[0] = 2 + 2 * n;
			reply[1] = 3;
			for (i = 0; i < n; i++)
				reply[2 + 2 * i] = strings[id][i];
			ctrl_in(reply, reply[0], len);
			return;
		}
	} else if (bm == 0 && br == 9 && val <= 1 && !idx && !len) {
		link_state(p, false);
		p->configured = val;
		p->alt = 0;
		uw(DCPCTR, 1 | 4);
		return;
	} else if (bm == 0x80 && br == 8 && !val && !idx) {
		reply[0] = p->configured;
		ctrl_in(reply, 1, len);
		return;
	} else if (bm == 1 && br == 11 && p->configured && !len &&
		   ((idx == 1 && val <= 1) || (idx == 0 && val == 0))) {
		if (idx == 1) {
			link_state(p, false);
			p->alt = val;
			if (val)
				link_state(p, true);
		}
		uw(DCPCTR, 1 | 4);
		return;
	} else if (bm == 0x81 && br == 10 && p->configured && idx <= 1) {
		reply[0] = idx == 1 ? p->alt : 0;
		ctrl_in(reply, 1, len);
		return;
	} else if ((bm == 0x80 || bm == 0x81 || bm == 0x82) && br == 0) {
		reply[0] = bm == 0x80 ? 1 : 0;	/* self-powered */
		ctrl_in(reply, 2, len);
		return;
	} else if (bm == 0x21 && br == 0x43 && idx == 0 && !len &&
		   p->configured) {	/* CDC SET_ETHERNET_PACKET_FILTER */
		uw(DCPCTR, 1 | 4);
		return;
	} else if (bm == 2 && br == 1 && val == 0 && !len &&
		   (idx == 0x81 || idx == 2)) {
		/* CLEAR_FEATURE(ENDPOINT_HALT): our bulk pipes never halt. */
		uw(DCPCTR, 1 | 4);
		return;
	}
	uw(DCPCTR, 2 | 4);	/* STALL unsupported control requests */
}

static void receive_frame(struct dp5_ecm *p)
{
	struct net_device *dev = p->dev;
	struct sk_buff *skb = NULL;
	unsigned int i, n;
	u16 st;

	uw(D0FIFOSEL, 0x0100 | RX_PIPE);
	st = ur(D0FIFOCTR);
	if (!(st & FRDY))
		return;
	n = st & 0xfff;
	if (netif_running(dev) && n >= ETH_HLEN && n <= ETH_FRAME_LEN + 1)
		skb = netdev_alloc_skb_ip_align(dev, n);
	if (skb) {
		u8 *dst = skb_put(skb, n);

		for (i = 0; i < n; i++)
			dst[i] = fifo_read(D0FIFO);
		skb->protocol = eth_type_trans(skb, dev);
		dev->stats.rx_packets++;
		dev->stats.rx_bytes += n;
	} else {
		dev->stats.rx_dropped++;
	}
	/* With 2048-byte capacity the model needs BCLR to pop the segment.
	 * Clear BRDY BEFORE BCLR, which relatches it if another frame waits. */
	uw(BRDYSTS, (u16)~RX_BIT);
	uw(D0FIFOCTR, BCLR);
	if (skb)
		netif_rx(skb);
}

static void poll_usb(struct timer_list *timer)
{
	struct dp5_ecm *p = timer_container_of(p, timer, poll);
	unsigned long flags;
	unsigned int budget = 8;
	u16 st;

	spin_lock_irqsave(&p->lock, flags);
	st = ur(INTSTS0);
	if (!(st & VBUS) && p->vbus) {
		link_state(p, false);
		p->configured = p->alt = 0;
	}
	p->vbus = !!(st & VBUS);
	if (st & DVST) {
		uw(INTSTS0, (u16)~DVST);
		if (((st >> 4) & 7) <= 2) {
			link_state(p, false);
			p->configured = p->alt = 0;
		}
	}
	if ((st & (CTRT | VALID)) == (CTRT | VALID))
		setup_request(p);
	if (p->configured && p->alt) {
		while (budget-- && (ur(BRDYSTS) & RX_BIT))
			receive_frame(p);
		if (p->tx_busy && (ur(BEMPSTS) & TX_BIT)) {
			uw(BEMPSTS, (u16)~TX_BIT);
			p->tx_busy = false;
			if (netif_running(p->dev))
				netif_wake_queue(p->dev);
		}
	}
	spin_unlock_irqrestore(&p->lock, flags);
	mod_timer(&p->poll, jiffies + 1);
}

static netdev_tx_t transmit(struct sk_buff *skb, struct net_device *dev)
{
	struct dp5_ecm *p = netdev_priv(dev);
	unsigned long flags;
	unsigned int i, n;
	u8 *frame = p->frame;

	if (skb->len > sizeof(p->frame) || skb_copy_bits(skb, 0, frame, skb->len)) {
		dev->stats.tx_dropped++;
		dev_kfree_skb(skb);
		return NETDEV_TX_OK;
	}
	n = max_t(unsigned int, skb->len, ETH_ZLEN);
	memset(frame + skb->len, 0, n - skb->len);
	spin_lock_irqsave(&p->lock, flags);
	if (!p->configured || !p->alt || !p->vbus) {
		spin_unlock_irqrestore(&p->lock, flags);
		dev->stats.tx_dropped++;
		dev_kfree_skb(skb);
		return NETDEV_TX_OK;
	}
	if (p->tx_busy) {
		netif_stop_queue(dev);
		spin_unlock_irqrestore(&p->lock, flags);
		return NETDEV_TX_BUSY;
	}
	netif_stop_queue(dev);
	uw(D1FIFOSEL, 0x0100 | TX_PIPE);
	if (!(ur(D1FIFOCTR) & FRDY)) {
		spin_unlock_irqrestore(&p->lock, flags);
		dev->stats.tx_dropped++;
		netif_wake_queue(dev);
		dev_kfree_skb(skb);
		return NETDEV_TX_OK;
	}
	for (i = 0; i < n; i++)
		fifo_write(D1FIFO, frame[i]);
	uw(D1FIFOCTR, BVAL);
	/* A frame ending on a USB packet boundary needs a separate ZLP. */
	if (!(n % MPS))
		uw(D1FIFOCTR, BVAL);
	p->tx_busy = true;
	dev->stats.tx_packets++;
	dev->stats.tx_bytes += n;
	spin_unlock_irqrestore(&p->lock, flags);
	dev_kfree_skb(skb);
	return NETDEV_TX_OK;
}

static int ecm_open(struct net_device *dev)
{
	struct dp5_ecm *p = netdev_priv(dev);
	unsigned long flags;

	spin_lock_irqsave(&p->lock, flags);
	if (p->configured && p->alt && !p->tx_busy)
		netif_start_queue(dev);
	else
		netif_stop_queue(dev);
	spin_unlock_irqrestore(&p->lock, flags);
	return 0;
}
static int ecm_stop(struct net_device *dev)
{
	netif_stop_queue(dev);
	return 0;
}
static const struct net_device_ops ops = {
	.ndo_open = ecm_open,
	.ndo_stop = ecm_stop,
	.ndo_start_xmit = transmit,
	.ndo_validate_addr = eth_validate_addr,
	.ndo_set_mac_address = eth_mac_addr,
};

static int dp5_ecm_register(void)
{
	struct net_device *dev;
	int err;

	if (!usb_enabled)
		return -ENODEV;
	BUILD_BUG_ON(sizeof(config) != 73);
	dev = alloc_etherdev(sizeof(struct dp5_ecm));
	if (!dev)
		return -ENOMEM;
	strscpy(dev->name, "usb0", IFNAMSIZ);
	dev->netdev_ops = &ops;
	dev->min_mtu = 68;
	dev->max_mtu = ETH_DATA_LEN;
	dev->tx_queue_len = 8;
	eth_hw_addr_set(dev, local_mac);
	ecm = netdev_priv(dev);
	ecm->dev = dev;
	spin_lock_init(&ecm->lock);
	timer_setup(&ecm->poll, poll_usb, 0);
	netif_carrier_off(dev);
	err = register_netdev(dev);
	if (err) {
		free_netdev(dev);
		return err;
	}
	/* Detach from stock firmware and reinitialize only the function block. */
	uw(SYSCFG, 0x0400);
	uw(BUSWAIT, 5);
	uw(INTENB0, 0);
	uw(INTENB1, 0);
	uw(BRDYENB, 0);
	uw(NRDYENB, 0);
	uw(BEMPENB, 0);
	uw(INTSTS0, 0);
	uw(BRDYSTS, 0);
	uw(BEMPSTS, 0);
	uw(DCPMAXP, 64);
	pipe_config(RX_PIPE, 0x4002, 8);
	pipe_config(TX_PIPE, 0x4011, 40);
	uw(SYSCFG, 0x0491);	/* SCKE | HSE | DPRPU | USBE */
	mod_timer(&ecm->poll, jiffies + 1);
	pr_info("dp5: USB CDC ECM function usb0 (experimental)\n");
	return 0;
}
/* Physical use is explicitly opt-in: the FIFO setup is only validated
 * in ExQlem. Delay device allocation on the 4 MiB profile. */
#ifdef CONFIG_SH_DP5_LOWRAM
static DEFINE_MUTEX(usb_start_lock);
static bool usb_started;
static int usb_ctl_open(struct inode *inode, struct file *file)
{
	int rc = 0;
	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	mutex_lock(&usb_start_lock);
	if (!usb_started) {
		rc = dp5_ecm_register();
		if (!rc)
			usb_started = true;
	}
	mutex_unlock(&usb_start_lock);
	return rc;
}
static const struct file_operations usb_ctl_ops = {
	.open = usb_ctl_open,
	.llseek = no_llseek,
};
static struct miscdevice usb_ctl = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "dp5usbctl",
	.fops = &usb_ctl_ops,
	.mode = 0600,
};
#endif
static int __init dp5_ecm_init(void)
{
	if (!usb_enabled)
		return 0;
#ifdef CONFIG_SH_DP5_LOWRAM
	return misc_register(&usb_ctl);
#else
	return dp5_ecm_register();
#endif
}
device_initcall(dp5_ecm_init);
