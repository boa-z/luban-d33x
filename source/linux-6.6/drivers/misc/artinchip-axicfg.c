// SPDX-License-Identifier: GPL-2.0-only
/*
 * AXICFG driver of ArtInChip SoC
 *
 * AXICFG configures the master ports of AXI Matrix:
 *  - QoS priority: override the AxQOS of each master, or pass through
 *  - Bandwidth limiting: token based rate limiter (basic rate / burst rate
 *    / burst limit)
 *  - CPU region QoS: address region based QoS override for the CPU,
 *    separately for read and write channel
 *
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 * Authors:  jiji.chen <jiji.chen@artinchip.com>
 */
#include <linux/debugfs.h>
#include <linux/device.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of_device.h>
#include <linux/platform_device.h>
#include <linux/pm.h>
#include <linux/seq_file.h>
#include <linux/sysfs.h>

/* Per-port configuration, G = group, P = port in group */
#define AXICFG_W_CFG0(g, p)	(0x000 + (g) * 0x100 + (p) * 0x20)
#define AXICFG_W_CFG1(g, p)	(0x004 + (g) * 0x100 + (p) * 0x20)
#define AXICFG_R_CFG0(g, p)	(0x010 + (g) * 0x100 + (p) * 0x20)
#define AXICFG_R_CFG1(g, p)	(0x014 + (g) * 0x100 + (p) * 0x20)

/* CFG0 bit fields (shared by read/write channel) */
#define CFG0_QOS_VAL		GENMASK(27, 24)
#define CFG0_QOS_SEL		BIT(16)
#define CFG0_BURST_LIMIT	GENMASK(15, 8)
#define CFG0_SLV_READY		BIT(1)
#define CFG0_REGULATOR_EN	BIT(0)

/* CFG1 bit fields (shared by read/write channel) */
#define CFG1_BURST_RATE		GENMASK(27, 16)
#define CFG1_BASIC_RATE		GENMASK(11, 0)

/* CPU region QoS registers.
 * NOTE: the manual names write-channel fields OUT_REGION_QOS_VAL /
 * REGION_QOS_VAL and read-channel fields NOHIT_QOS_VAL / HIT_QOS_VAL.
 * They are semantically identical (outside/miss, inside/hit).
 */
#define AXICFG_REGION_W_CTL	0xF00	/* [31:28] miss QoS [27:24] hit QoS [16] enable */
#define AXICFG_REGION_W_SADDR	0xF08	/* [31:12], low 12 bits fixed to 0 */
#define AXICFG_REGION_W_EADDR	0xF0C
#define AXICFG_REGION_R_CTL	0xF20
#define AXICFG_REGION_R_SADDR	0xF28
#define AXICFG_REGION_R_EADDR	0xF2C

#define AXICFG_VER		0xFFC

#define AXICFG_GROUP_MAX	5
#define AXICFG_PORT_MAX		8

/* Port map of AXICFG v2.1 (main domain, d33x) */
struct axicfg_port {
	const char *name;
	u8 g;
	u8 p;
};

static const struct axicfg_port ports_v21[] = {
	{ "cpu",		0, 0 },
	{ "dma0",		0, 1 },
	{ "dma1",		0, 2 },
	{ "ce",			0, 3 },
	{ "harb0",		0, 4 },
	{ "harb1",		0, 5 },
	{ "rtss",		1, 0 },
	{ "ve",			2, 0 },
	{ "de",			3, 0 },
	{ "dvp",		3, 1 },
	{ "mipi_csi",		3, 2 },
	{ "mipi_dsi_rx",	3, 3 },
	{ "lvds_rx",		3, 4 },
	{ "dit",		4, 0 },
	{ "ge",			4, 1 },
	{ /* sentinel */ }
};

/* Port map of AXICFG v2.2 */
static const struct axicfg_port ports_v22[] = {
	{ "cpu_sram",		0, 0 },
	{ "dma",		0, 1 },
	{ "ce",			0, 2 },
	{ "harb0",		0, 3 },
	{ "harb1",		0, 4 },
	{ "cpu_dram",		1, 0 },
	{ "ve",			2, 0 },
	{ "de",			3, 0 },
	{ "dvp",		3, 1 },
	{ "hdmi_rx",		3, 2 },
	{ "dit",		4, 0 },
	{ "ge",			4, 1 },
	{ /* sentinel */ }
};

/* SoC/IP specific data */
struct axicfg_drv_data {
	const struct axicfg_port *ports;
	/* The 0xF00 CPU region block is not listed in the v2.2
	 * register list, keep it disabled there until confirmed
	 * on real silicon.
	 */
	bool has_region;
};

static const struct axicfg_drv_data drv_data_v21 = {
	.ports = ports_v21,
	.has_region = true,
};

static const struct axicfg_drv_data drv_data_v22 = {
	.ports = ports_v22,
	.has_region = false,
};

/* Attribute instance: one sysfs file, one register field */
struct axicfg_attr {
	struct device_attribute dev_attr;
	u32 reg_off;
	u32 shift;
	u32 mask;
	u32 max;
	bool hex;
	bool addr;	/* address field: low 12 bits must be 0 */
};

/* Template of a port register field */
struct axicfg_port_field {
	const char *name;
	u8 dir;		/* 0: write channel, 1: read channel */
	u8 cfg;		/* 0: CFG0, 1: CFG1 */
	u32 shift;
	u32 mask;
	u32 max;
};

static const struct axicfg_port_field port_fields[] = {
	{ "w_qos_sel",		0, 0, 16, BIT(16),		1 },
	{ "w_qos_val",		0, 0, 24, GENMASK(27, 24),	15 },
	{ "w_burst_limit",	0, 0, 8,  GENMASK(15, 8),	255 },
	{ "w_slv_ready",	0, 0, 1,  BIT(1),		1 },
	{ "w_regulator_en",	0, 0, 0,  BIT(0),		1 },
	{ "w_burst_rate",	0, 1, 16, GENMASK(27, 16),	4095 },
	{ "w_basic_rate",	0, 1, 0,  GENMASK(11, 0),	4095 },
	{ "r_qos_sel",		1, 0, 16, BIT(16),		1 },
	{ "r_qos_val",		1, 0, 24, GENMASK(27, 24),	15 },
	{ "r_burst_limit",	1, 0, 8,  GENMASK(15, 8),	255 },
	{ "r_slv_ready",	1, 0, 1,  BIT(1),		1 },
	{ "r_regulator_en",	1, 0, 0,  BIT(0),		1 },
	{ "r_burst_rate",	1, 1, 16, GENMASK(27, 16),	4095 },
	{ "r_basic_rate",	1, 1, 0,  GENMASK(11, 0),	4095 },
};

/* Template of a CPU region register field */
struct axicfg_region_field {
	const char *name;
	u32 reg_off;
	u32 shift;
	u32 mask;
	u32 max;
	bool hex;
	bool addr;	/* address field: low 12 bits must be 0 */
};

static const struct axicfg_region_field region_fields[] = {
	{ "w_enable",	AXICFG_REGION_W_CTL,	16, BIT(16),		1,	false, false },
	{ "w_hit_qos",	AXICFG_REGION_W_CTL,	24, GENMASK(27, 24),	15,	false, false },
	{ "w_miss_qos",	AXICFG_REGION_W_CTL,	28, GENMASK(31, 28),	15,	false, false },
	{ "w_start",	AXICFG_REGION_W_SADDR,	0,  GENMASK(31, 12),	U32_MAX, true,  true },
	{ "w_end",	AXICFG_REGION_W_EADDR,	0,  GENMASK(31, 12),	U32_MAX, true,  true },
	{ "r_enable",	AXICFG_REGION_R_CTL,	16, BIT(16),		1,	false, false },
	{ "r_hit_qos",	AXICFG_REGION_R_CTL,	24, GENMASK(27, 24),	15,	false, false },
	{ "r_miss_qos",	AXICFG_REGION_R_CTL,	28, GENMASK(31, 28),	15,	false, false },
	{ "r_start",	AXICFG_REGION_R_SADDR,	0,  GENMASK(31, 12),	U32_MAX, true,  true },
	{ "r_end",	AXICFG_REGION_R_EADDR,	0,  GENMASK(31, 12),	U32_MAX, true,  true },
};

static const u32 axicfg_region_regs[] = {
	AXICFG_REGION_W_CTL, AXICFG_REGION_W_SADDR, AXICFG_REGION_W_EADDR,
	AXICFG_REGION_R_CTL, AXICFG_REGION_R_SADDR, AXICFG_REGION_R_EADDR,
};

#define AXICFG_SHADOW_NUM	(AXICFG_GROUP_MAX * AXICFG_PORT_MAX * 4 + \
				 ARRAY_SIZE(axicfg_region_regs))

struct axicfg_port_ctx {
	struct axicfg_attr attrs[ARRAY_SIZE(port_fields)];
	struct attribute *attr_ptrs[ARRAY_SIZE(port_fields) + 1];
	struct attribute_group grp;
};

struct axicfg_region_ctx {
	struct axicfg_attr attrs[ARRAY_SIZE(region_fields)];
	struct attribute *attr_ptrs[ARRAY_SIZE(region_fields) + 1];
	struct attribute_group grp;
};

struct axicfg_dev {
	void __iomem *base;
	phys_addr_t phys;
	const struct axicfg_port *ports;
	u32 port_num;
	bool has_region;
	struct axicfg_port_ctx *ctx;
	struct axicfg_region_ctx region;
	struct dentry *dbgfs;
	u32 shadow[AXICFG_SHADOW_NUM];
};

static u32 axicfg_port_reg_off(u32 dir, u32 cfg, u32 g, u32 p)
{
	if (dir == 0)
		return cfg ? AXICFG_W_CFG1(g, p) : AXICFG_W_CFG0(g, p);

	return cfg ? AXICFG_R_CFG1(g, p) : AXICFG_R_CFG0(g, p);
}

static ssize_t axicfg_attr_show(struct device *dev,
				struct device_attribute *da, char *buf)
{
	struct axicfg_dev *axicfg = dev_get_drvdata(dev);
	struct axicfg_attr *attr = container_of(da, struct axicfg_attr,
						dev_attr);
	u32 val = readl(axicfg->base + attr->reg_off);

	val = (val & attr->mask) >> attr->shift;

	if (attr->hex)
		return sprintf(buf, "0x%08x\n", val);

	return sprintf(buf, "%u\n", val);
}

static ssize_t axicfg_attr_store(struct device *dev,
				 struct device_attribute *da,
				 const char *buf, size_t size)
{
	struct axicfg_dev *axicfg = dev_get_drvdata(dev);
	struct axicfg_attr *attr = container_of(da, struct axicfg_attr,
						dev_attr);
	u32 val, reg;
	int ret;

	ret = kstrtouint(buf, attr->hex ? 0 : 10, &val);
	if (ret)
		return ret;

	if (val > attr->max)
		return -EINVAL;

	/* Region address, low 12 bits are fixed to 0 */
	if (attr->addr && (val & GENMASK(11, 0)))
		return -EINVAL;

	reg = readl(axicfg->base + attr->reg_off);
	reg &= ~attr->mask;
	reg |= (val << attr->shift) & attr->mask;
	writel(reg, axicfg->base + attr->reg_off);

	return size;
}

static void axicfg_attr_init(struct axicfg_attr *a, const char *name,
			     u32 reg_off, u32 shift, u32 mask, u32 max,
			     bool hex, bool addr)
{
	a->dev_attr.attr.name = name;
	a->dev_attr.attr.mode = 0644;
	a->dev_attr.show = axicfg_attr_show;
	a->dev_attr.store = axicfg_attr_store;
	a->reg_off = reg_off;
	a->shift = shift;
	a->mask = mask;
	a->max = max;
	a->hex = hex;
	a->addr = addr;
}

static void axicfg_port_ctx_init(struct axicfg_port_ctx *ctx,
				 const struct axicfg_port *port)
{
	u32 i, off;

	for (i = 0; i < ARRAY_SIZE(port_fields); i++) {
		off = axicfg_port_reg_off(port_fields[i].dir, port_fields[i].cfg,
					  port->g, port->p);
		axicfg_attr_init(&ctx->attrs[i], port_fields[i].name, off,
				 port_fields[i].shift, port_fields[i].mask,
				 port_fields[i].max, false, false);
		ctx->attr_ptrs[i] = &ctx->attrs[i].dev_attr.attr;
	}
	ctx->attr_ptrs[i] = NULL;
	ctx->grp.name = port->name;
	ctx->grp.attrs = ctx->attr_ptrs;
}

static void axicfg_region_ctx_init(struct axicfg_region_ctx *ctx)
{
	u32 i;

	for (i = 0; i < ARRAY_SIZE(region_fields); i++) {
		axicfg_attr_init(&ctx->attrs[i], region_fields[i].name,
				 region_fields[i].reg_off,
				 region_fields[i].shift, region_fields[i].mask,
				 region_fields[i].max, region_fields[i].hex,
				 region_fields[i].addr);
		ctx->attr_ptrs[i] = &ctx->attrs[i].dev_attr.attr;
	}
	ctx->attr_ptrs[i] = NULL;
	ctx->grp.name = "cpu_region";
	ctx->grp.attrs = ctx->attr_ptrs;
}

static ssize_t version_show(struct device *dev,
			    struct device_attribute *attr, char *buf)
{
	struct axicfg_dev *axicfg = dev_get_drvdata(dev);
	u32 ver = readl(axicfg->base + AXICFG_VER);

	return sprintf(buf, "%d.%d\n", ver >> 8, ver & 0xff);
}
static DEVICE_ATTR_RO(version);

static int axicfg_regs_show(struct seq_file *s, void *unused)
{
	struct axicfg_dev *axicfg = s->private;
	u32 i, ver;

	ver = readl(axicfg->base + AXICFG_VER);
	seq_printf(s, "AXICFG @ %pap, version %d.%d (0x%08x)\n",
		   &axicfg->phys, ver >> 8, ver & 0xff, ver);

	for (i = 0; i < axicfg->port_num; i++) {
		const struct axicfg_port *pt = &axicfg->ports[i];

		seq_printf(s, "G%u P%u %-12s w_cfg0=0x%08x w_cfg1=0x%08x r_cfg0=0x%08x r_cfg1=0x%08x\n",
			   pt->g, pt->p, pt->name,
			   readl(axicfg->base + AXICFG_W_CFG0(pt->g, pt->p)),
			   readl(axicfg->base + AXICFG_W_CFG1(pt->g, pt->p)),
			   readl(axicfg->base + AXICFG_R_CFG0(pt->g, pt->p)),
			   readl(axicfg->base + AXICFG_R_CFG1(pt->g, pt->p)));
	}

	if (axicfg->has_region) {
		seq_printf(s, "cpu_region w: ctl=0x%08x saddr=0x%08x eaddr=0x%08x\n",
			   readl(axicfg->base + AXICFG_REGION_W_CTL),
			   readl(axicfg->base + AXICFG_REGION_W_SADDR),
			   readl(axicfg->base + AXICFG_REGION_W_EADDR));
		seq_printf(s, "cpu_region r: ctl=0x%08x saddr=0x%08x eaddr=0x%08x\n",
			   readl(axicfg->base + AXICFG_REGION_R_CTL),
			   readl(axicfg->base + AXICFG_REGION_R_SADDR),
			   readl(axicfg->base + AXICFG_REGION_R_EADDR));
	}

	return 0;
}
DEFINE_SHOW_ATTRIBUTE(axicfg_regs);

static bool axicfg_find_port(struct axicfg_dev *axicfg, u8 g, u8 p)
{
	u32 i;

	for (i = 0; i < axicfg->port_num; i++)
		if (axicfg->ports[i].g == g && axicfg->ports[i].p == p)
			return true;

	return false;
}

static void axicfg_port_set_qos(struct axicfg_dev *axicfg, u8 g, u8 p,
				u8 sel, u8 val)
{
	u32 reg;

	/* Apply to both write and read channel */
	reg = readl(axicfg->base + AXICFG_W_CFG0(g, p));
	reg &= ~(CFG0_QOS_SEL | CFG0_QOS_VAL);
	reg |= (sel << 16) | (val << 24);
	writel(reg, axicfg->base + AXICFG_W_CFG0(g, p));

	reg = readl(axicfg->base + AXICFG_R_CFG0(g, p));
	reg &= ~(CFG0_QOS_SEL | CFG0_QOS_VAL);
	reg |= (sel << 16) | (val << 24);
	writel(reg, axicfg->base + AXICFG_R_CFG0(g, p));
}

/* Apply the default QoS configured in DT, one group per port:
 * artinchip,port-qos = <group G port P qos_sel qos_val>
 * Absent property keeps the bootloader configuration untouched.
 */
static void axicfg_apply_dt_config(struct axicfg_dev *axicfg,
				   struct device *dev)
{
	struct device_node *np = dev->of_node;
	u32 cells[4], g, p, sel, val;
	int i, j, n, ret;

	n = of_property_count_elems_of_size(np, "artinchip,port-qos",
					   sizeof(u32));
	if (n <= 0)
		return;

	if (n % 4) {
		dev_warn(dev, "port-qos: %d cells is not a multiple of 4, ignored\n",
			 n);
		return;
	}

	for (i = 0; i < n; i += 4) {
		for (j = 0; j < 4; j++) {
			ret = of_property_read_u32_index(np, "artinchip,port-qos",
							 i + j, &cells[j]);
			if (ret)
				break;
		}
		if (ret) {
			dev_warn(dev, "port-qos: read failed at %d (%d)\n", i, ret);
			break;
		}

		g = cells[0];
		p = cells[1];
		sel = cells[2];
		val = cells[3];

		if (sel > 1 || val > 15) {
			dev_warn(dev, "port-qos: G%u P%u invalid sel=%u val=%u\n",
				 g, p, sel, val);
			continue;
		}

		if (!axicfg_find_port(axicfg, g, p)) {
			dev_warn(dev, "port-qos: unknown G%u P%u\n", g, p);
			continue;
		}

		axicfg_port_set_qos(axicfg, g, p, sel, val);
		dev_info(dev, "port-qos: G%u P%u qos_sel=%u qos_val=%u\n",
			 g, p, sel, val);
	}
}

static int axicfg_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	const struct axicfg_drv_data *drv_data;
	struct axicfg_dev *axicfg;
	struct resource *res;
	u32 i, ver;
	int ret;

	axicfg = devm_kzalloc(dev, sizeof(*axicfg), GFP_KERNEL);
	if (!axicfg)
		return -ENOMEM;

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	axicfg->base = devm_ioremap_resource(dev, res);
	if (IS_ERR(axicfg->base))
		return PTR_ERR(axicfg->base);
	axicfg->phys = res->start;

	drv_data = of_device_get_match_data(dev);
	if (!drv_data || !drv_data->ports)
		return -ENODEV;

	axicfg->ports = drv_data->ports;
	axicfg->has_region = drv_data->has_region;

	for (axicfg->port_num = 0;
	     axicfg->ports[axicfg->port_num].name; axicfg->port_num++)
		;

	platform_set_drvdata(pdev, axicfg);

	axicfg->ctx = devm_kcalloc(dev, axicfg->port_num, sizeof(*axicfg->ctx),
				   GFP_KERNEL);
	if (!axicfg->ctx)
		return -ENOMEM;

	ver = readl(axicfg->base + AXICFG_VER);
	dev_info(dev, "ArtInChip AXICFG v%d.%d Loaded\n", ver >> 8, ver & 0xff);

	/* The driver does not modify registers at probe unless the DT
	 * explicitly configures "artinchip,port-qos": it provides a runtime
	 * configuration interface and preserves whatever the bootloader
	 * has set up.
	 */
	axicfg_apply_dt_config(axicfg, dev);

	ret = sysfs_create_file(&dev->kobj, &dev_attr_version.attr);
	if (ret)
		return ret;

	for (i = 0; i < axicfg->port_num; i++) {
		axicfg_port_ctx_init(&axicfg->ctx[i], &axicfg->ports[i]);
		ret = sysfs_create_group(&dev->kobj, &axicfg->ctx[i].grp);
		if (ret)
			goto fail_ports;
	}

	if (axicfg->has_region) {
		axicfg_region_ctx_init(&axicfg->region);
		ret = sysfs_create_group(&dev->kobj, &axicfg->region.grp);
		if (ret)
			goto fail_ports;
	}

	axicfg->dbgfs = debugfs_create_dir("axicfg", NULL);
	debugfs_create_file("regs", 0444, axicfg->dbgfs, axicfg,
			    &axicfg_regs_fops);

	return 0;

fail_ports:
	while (i-- > 0)
		sysfs_remove_group(&dev->kobj, &axicfg->ctx[i].grp);
	sysfs_remove_file(&dev->kobj, &dev_attr_version.attr);

	return ret;
}

static int axicfg_remove(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct axicfg_dev *axicfg = platform_get_drvdata(pdev);
	u32 i;

	debugfs_remove_recursive(axicfg->dbgfs);
	if (axicfg->has_region)
		sysfs_remove_group(&dev->kobj, &axicfg->region.grp);
	for (i = 0; i < axicfg->port_num; i++)
		sysfs_remove_group(&dev->kobj, &axicfg->ctx[i].grp);
	sysfs_remove_file(&dev->kobj, &dev_attr_version.attr);

	return 0;
}

#ifdef CONFIG_PM_SLEEP
static void axicfg_save_regs(struct axicfg_dev *axicfg, u32 *dst)
{
	u32 i = 0, g, p;

	for (g = 0; g < AXICFG_GROUP_MAX; g++)
		for (p = 0; p < AXICFG_PORT_MAX; p++) {
			dst[i++] = readl(axicfg->base + AXICFG_W_CFG0(g, p));
			dst[i++] = readl(axicfg->base + AXICFG_W_CFG1(g, p));
			dst[i++] = readl(axicfg->base + AXICFG_R_CFG0(g, p));
			dst[i++] = readl(axicfg->base + AXICFG_R_CFG1(g, p));
		}

	if (axicfg->has_region)
		for (p = 0; p < ARRAY_SIZE(axicfg_region_regs); p++)
			dst[i++] = readl(axicfg->base + axicfg_region_regs[p]);
}

static void axicfg_restore_regs(struct axicfg_dev *axicfg, const u32 *src)
{
	u32 i = 0, g, p;

	for (g = 0; g < AXICFG_GROUP_MAX; g++)
		for (p = 0; p < AXICFG_PORT_MAX; p++) {
			writel(src[i++], axicfg->base + AXICFG_W_CFG0(g, p));
			writel(src[i++], axicfg->base + AXICFG_W_CFG1(g, p));
			writel(src[i++], axicfg->base + AXICFG_R_CFG0(g, p));
			writel(src[i++], axicfg->base + AXICFG_R_CFG1(g, p));
		}

	if (axicfg->has_region)
		for (p = 0; p < ARRAY_SIZE(axicfg_region_regs); p++)
			writel(src[i++], axicfg->base + axicfg_region_regs[p]);
}

static int axicfg_suspend(struct device *dev)
{
	struct axicfg_dev *axicfg = dev_get_drvdata(dev);

	axicfg_save_regs(axicfg, axicfg->shadow);

	return 0;
}

static int axicfg_resume(struct device *dev)
{
	struct axicfg_dev *axicfg = dev_get_drvdata(dev);

	axicfg_restore_regs(axicfg, axicfg->shadow);

	return 0;
}

static const struct dev_pm_ops axicfg_pm_ops = {
	SET_SYSTEM_SLEEP_PM_OPS(axicfg_suspend, axicfg_resume)
};

#define AXICFG_PM_OPS	(&axicfg_pm_ops)
#else
#define AXICFG_PM_OPS	NULL
#endif

static const struct of_device_id aic_axicfg_match[] = {
	{ .compatible = "artinchip,aic-axicfg-v2.1", .data = &drv_data_v21 },
	{ .compatible = "artinchip,aic-axicfg-v2.2", .data = &drv_data_v22 },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, aic_axicfg_match);

static struct platform_driver axicfg_driver = {
	.probe	= axicfg_probe,
	.remove	= axicfg_remove,
	.driver	= {
		.name		= "aic-axicfg",
		.of_match_table	= aic_axicfg_match,
		.pm		= AXICFG_PM_OPS,
	},
};

module_platform_driver(axicfg_driver);

MODULE_DESCRIPTION("ArtInChip AXICFG driver");
MODULE_AUTHOR("jiji.chen <jiji.chen@artinchip.com>");
MODULE_LICENSE("GPL");
MODULE_ALIAS("platform:aic-axicfg");
