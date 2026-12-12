// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd
 *
 * Tiny char device exposing the 32-bit global timer counter (GTC) as
 * /dev/aicgtc.  The fast-boot init stamps its startup progress with this
 * counter; mapping the same register through /dev/mem took ~117ms for the
 * first open()+mmap() on this SoC, which showed up as a bogus delay between
 * exec and the first init instruction.
 */

#include <linux/fs.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/miscdevice.h>
#include <linux/of.h>
#include <linux/uaccess.h>

/* The counter sits 0x08 bytes into the global-timer block */
#define AIC_GTC_COUNTER_OFFSET	0x08

static void __iomem *gtc_base;

static ssize_t gtc_read(struct file *file, char __user *buf, size_t len,
			loff_t *ppos)
{
	u32 val;
	size_t n;

	if (*ppos < 0 || *ppos >= sizeof(val))
		return 0;

	n = min_t(size_t, len, sizeof(val) - *ppos);
	val = readl(gtc_base + *ppos);
	if (copy_to_user(buf, &val, n))
		return -EFAULT;

	*ppos += n;

	return n;
}

static const struct file_operations gtc_fops = {
	.owner	= THIS_MODULE,
	.read	= gtc_read,
	.llseek	= default_llseek,
};

static struct miscdevice gtc_dev = {
	.minor	= MISC_DYNAMIC_MINOR,
	.name	= "aicgtc",
	.fops	= &gtc_fops,
	.mode	= 0444,
};

static int __init gtc_init(void)
{
	struct device_node *np;
	u32 base;

	np = of_find_node_by_path("/cpus");
	if (!np)
		return -ENODEV;
	if (of_property_read_u32(np, "gtc-base", &base)) {
		of_node_put(np);
		return -ENODEV;
	}
	of_node_put(np);

	gtc_base = ioremap(base + AIC_GTC_COUNTER_OFFSET, sizeof(u32));
	if (!gtc_base)
		return -ENOMEM;

	return misc_register(&gtc_dev);
}
device_initcall(gtc_init);
