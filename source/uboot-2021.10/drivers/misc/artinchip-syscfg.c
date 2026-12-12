// SPDX-License-Identifier: GPL-2.0-only
/*
 * Syscfg driver of ArtInChip SoC
 *
 * Copyright (C) 2020-2021 ArtInChip Technology Co., Ltd.
 * Authors:  Huahui Mai <huahui.mai@artinchip.com>
 */

#include <common.h>
#include <dm.h>
#include <misc.h>
#include <clk.h>
#include <reset.h>
#include <dm/ofnode.h>
#include <linux/io.h>
#include <linux/bitops.h>
#include <linux/delay.h>
#include <artinchip-syscfg.h>

DECLARE_GLOBAL_DATA_PTR;

/* Register of Syscfg */

#define SYSCFG_USB0_CFG		0x40C
#define SYSCFG_GMAC0_CFG	0x410
#define SYSCFG_GMAC1_CFG	0x414
#define SYSCFG_USB0_RES_CFG	0x048
#define SYSCFG_USB1_RES_CFG	0x04C

#define SYSCFG_USB0_HOST_MODE			0
#define SYSCFG_USB0_DEVICE_MODE			1

#define SYSCFG_GMAC_RXDLY_SEL_SHIFT		24
#define SYSCFG_GMAC_RXDLY_SEL_MASK		GENMASK(28, 24)
#define SYSCFG_GMAC_TXDLY_SEL_SHIFT		16
#define SYSCFG_GMAC_TXDLY_SEL_MASK		GENMASK(20, 16)
#define SYSCFG_GMAC_SW_TXCLK_DIV2_SHIFT		12
#define SYSCFG_GMAC_SW_TXCLK_DIV2_MASK		GENMASK(15, 12)
#define SYSCFG_GMAC_SW_TXCLK_DIV1_SHIFT		8
#define SYSCFG_GMAC_SW_TXCLK_DIV1_MASK		GENMASK(11, 8)
#define SYSCFG_GMAC_SW_TXCLK_DIV_EN		BIT(5)
#define SYSCFG_GMAC_RMII_EXTCLK_SEL		BIT(4)
#define SYSCFG_GMAC_PHY_RGMII_1000M		BIT(0)

struct syscfg_dev {
	void __iomem *regs;
	struct udevice *dev;
	struct clk clk;
	struct reset_ctl rst;
};
static struct syscfg_dev *g_syscfg;

u32 syscfg_readl(u32 offset)
{
	if (!g_syscfg || !g_syscfg->regs)
		return 0;

	return readl(g_syscfg->regs + offset);
}
EXPORT_SYMBOL_GPL(syscfg_readl);

int syscfg_writel(u32 offset, u32 value)
{
	if (!g_syscfg || !g_syscfg->regs)
		return -ENODEV;

	writel(value, g_syscfg->regs + offset);
	return 0;
}
EXPORT_SYMBOL_GPL(syscfg_writel);


static int syscfg_usb_init(struct syscfg_dev *syscfg)
{
	ofnode dev_np, host_np;
	s32 ret = -1;
	u32 dev_val = 0, host_val = 0;

	dev_np = ofnode_by_compatible(ofnode_null(), "artinchip,aic-udc-v1.0");
	host_np = ofnode_by_compatible(ofnode_null(), "artinchip,aic-usbh-v1.0");

	ret = ofnode_read_u32(dev_np, "aic,usbd-ext-resistance", &dev_val);
	if (ret) {
		debug("Can't find max-speed\n");
	}

	if (dev_val) {
		writel(dev_val, g_syscfg->regs + SYSCFG_USB0_RES_CFG);
		printf("syscfg: set usb dev res to 0x%x\n", readl(g_syscfg->regs + SYSCFG_USB0_RES_CFG));
	}

	ret = ofnode_read_u32(host_np, "aic,usbh-ext-resistance", &host_val);
	if (ret) {
		debug("Can't find max-speed\n");
	}

	if (host_val) {
		writel(host_val, g_syscfg->regs + SYSCFG_USB0_RES_CFG);
		writel(host_val, g_syscfg->regs + SYSCFG_USB1_RES_CFG);
		printf("syscfg: set usb host res to 0x%x\n", readl(g_syscfg->regs + SYSCFG_USB0_RES_CFG));
	}

	return 0;
}

static int syscfg_gmac_init(struct syscfg_dev *syscfg, int ch)
{
	ofnode np0, np1, np;
	void __iomem *cfg_reg = ch ? (syscfg->regs + SYSCFG_GMAC1_CFG)
				: (syscfg->regs + SYSCFG_GMAC0_CFG);
	s32 cfg, ret;
	u32 val;
	const char *str;

	np0 = ofnode_by_compatible(ofnode_null(), "artinchip,aic-gmac");
	if (!ofnode_valid(np0)) {
		debug("Can't find np0 in dts\n");
		return -1;
	}
	if (ch) {
		np1 = ofnode_by_compatible(np0, "artinchip,aic-gmac");
		if (!ofnode_valid(np1)) {
			debug("Can't find np0 in dts\n");
			return -1;
		}
		np = np1;
	} else {
		np = np0;
	}

	cfg = readl(cfg_reg);

	str = ofnode_read_string(np, "phy-mode");
	if (!str) {
		debug("Can't find phy-mode\n");
	} else {
		if (strncmp(str, "rmgii", 5) == 0)
			cfg |= SYSCFG_GMAC_PHY_RGMII_1000M;
		else
			cfg &= ~SYSCFG_GMAC_PHY_RGMII_1000M;
	}

	ret = ofnode_read_u32(np, "max-speed", &val);
	if (ret) {
		debug("Can't find max-speed\n");
	} else {
		if (val == 1000)
			cfg |= SYSCFG_GMAC_PHY_RGMII_1000M;
		else
			cfg &= ~SYSCFG_GMAC_PHY_RGMII_1000M;
	}

	// TODO: read some parameters in gmac0/1 dts, set it to syscfg register
	writel(cfg, cfg_reg);
	return 0;
}

static int syscfg_bind(struct udevice *dev)
{
	struct syscfg_dev *syscfg = dev_get_plat(dev);
	int ret;

	syscfg->dev = dev;
	syscfg->regs = (void *)dev_read_addr(dev);
	if (IS_ERR(syscfg->regs))
		return PTR_ERR(syscfg->regs);

	ret = clk_get_by_index(dev, 0, &syscfg->clk);
	if (ret) {
		debug("no clock defined\n");
		return ret;
	}

	g_syscfg = syscfg;
	syscfg_usb_init(syscfg);
	syscfg_gmac_init(syscfg, 0);
	syscfg_gmac_init(syscfg, 1);

	debug("ArtInChip Syscfg Loaded\n");
	return 0;
}

static const struct udevice_id aic_syscfg_ids[] = {
	{ .compatible = "artinchip,aic-syscfg" },
	{ }
};

U_BOOT_DRIVER(syscfg) = {
	.name      = "artinchip_syscfg",
	.id        = UCLASS_MISC,
	.of_match  = aic_syscfg_ids,
	.bind      = syscfg_bind,
	.plat_auto = sizeof(struct syscfg_dev),
};
