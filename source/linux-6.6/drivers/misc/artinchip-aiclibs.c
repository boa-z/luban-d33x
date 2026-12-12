// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd
 *
 * Expose the SPL preloaded-library blob (see the "aic-libs" reserved-memory
 * node) as /dev/aiclibs.  Reading it through the kernel linear map is much
 * faster than mapping the physical range through /dev/mem, which is
 * uncached: the fast-boot init unpacks the blob during startup.
 */

#include <linux/fs.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/uaccess.h>

static phys_addr_t aiclibs_base;
static resource_size_t aiclibs_size;

static ssize_t aiclibs_read(struct file *file, char __user *buf, size_t len,
			    loff_t *ppos)
{
	if (!aiclibs_size || *ppos < 0 || *ppos >= aiclibs_size)
		return 0;

	len = min_t(size_t, len, aiclibs_size - *ppos);
	if (copy_to_user(buf, phys_to_virt(aiclibs_base + *ppos), len))
		return -EFAULT;

	*ppos += len;

	return len;
}

static const struct file_operations aiclibs_fops = {
	.owner		= THIS_MODULE,
	.read		= aiclibs_read,
	.llseek		= default_llseek,
};

static struct miscdevice aiclibs_dev = {
	.minor		= MISC_DYNAMIC_MINOR,
	.name		= "aiclibs",
	.fops		= &aiclibs_fops,
	.mode		= 0444,
};

static int __init aiclibs_init(void)
{
	struct device_node *np;
	struct resource res;

	np = of_find_node_by_name(NULL, "aic-libs");
	if (!np)
		return -ENODEV;

	if (of_address_to_resource(np, 0, &res)) {
		of_node_put(np);
		return -ENODEV;
	}
	of_node_put(np);

	aiclibs_base = res.start;
	aiclibs_size = resource_size(&res);
	if (!aiclibs_size)
		return -ENODEV;

	return misc_register(&aiclibs_dev);
}
device_initcall(aiclibs_init);
