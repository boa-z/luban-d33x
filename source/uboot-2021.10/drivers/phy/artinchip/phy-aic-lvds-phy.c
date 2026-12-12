// SPDX-License-Identifier: GPL-2.0+
/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 * Authors:  Zixuan Zhou <zixuan.zhou@artinchip.com>
 */

#include <clk.h>
#include <common.h>
#include <dm.h>
#include <dm/device_compat.h>
#include <generic-phy.h>
#include <reset.h>
#include <asm/io.h>

#define LVDS_TRX_REF_CFG		0x000
#define   IBIAS_EN			BIT(8)
#define   VREF_EN			BIT(0)
#define LVDS_TRX_RESCAL_CFG		0x004
#define   RXTERM_EN			BIT(2)
#define   RESCAL_EN			BIT(1)
#define LVDS_TRX_CFG0			0x010
#define   TX_LANE_EN			GENMASK(4, 0)
#define   TX_POL_MASK			GENMASK(12, 8)
#define   TX_POL(x)			((x) << 8)
#define LVDS_TRX_CFG2			0x018
#define   RX_FORMAT_MASK		GENMASK(17, 16)
#define   RX_FORMAT(x)			((x) << 16)
#define LVDS_TRX_PLL_CFG0		0x030
#define   PLL_EN				BIT(16)
#define LVDS_TRX_PLL_CFG1		0x034
#define   LDO_EN				BIT(0)

struct aic_lvds_phy {
	void __iomem *regs;
	struct clk clk;
	struct reset_ctl reset;
};

static int aic_lvds_phy_init(struct phy *phy)
{
	struct aic_lvds_phy *priv = dev_get_priv(phy->dev);
	int ret;

	ret = clk_enable(&priv->clk);
	if (ret) {
		dev_err(phy->dev, "Couldn't enable LVDS PHY clk\n");
		return ret;
	}

	ret = reset_deassert(&priv->reset);
	if (ret) {
		dev_err(phy->dev, "Couldn't deassert LVDS PHY\n");
		return ret;
	}

	return 0;
}

static int aic_lvds_txphy_configure(struct phy *phy, void *params)
{
	struct aic_lvds_phy *priv = dev_get_priv(phy->dev);
	struct phy_configure_opts_lvds *cfg = params;

	setbits_le32(priv->regs + LVDS_TRX_REF_CFG, IBIAS_EN | VREF_EN);
	setbits_le32(priv->regs + LVDS_TRX_RESCAL_CFG, RXTERM_EN | RESCAL_EN);
	setbits_le32(priv->regs + LVDS_TRX_PLL_CFG0, PLL_EN);
	setbits_le32(priv->regs + LVDS_TRX_PLL_CFG1, LDO_EN);
	clrsetbits_le32(priv->regs + LVDS_TRX_CFG2, RX_FORMAT_MASK,
			RX_FORMAT(cfg->mode));
	clrsetbits_le32(priv->regs + LVDS_TRX_CFG0, TX_POL_MASK,
			TX_POL(cfg->polarity));

	return 0;
}

static int aic_lvds_txphy_power_on(struct phy *phy)
{
	struct aic_lvds_phy *priv = dev_get_priv(phy->dev);

	setbits_le32(priv->regs + LVDS_TRX_CFG0, TX_LANE_EN);

	return 0;
}

static struct phy_ops aic_lvds_phy_ops = {
	.init		= aic_lvds_phy_init,
	.configure	= aic_lvds_txphy_configure,
	.power_on	= aic_lvds_txphy_power_on,
};

static int aic_lvds_phy_probe(struct udevice *dev)
{
	struct aic_lvds_phy *priv = dev_get_priv(dev);
	int ret;

	priv->regs = (void *)dev_read_addr(dev);
	if (IS_ERR(priv->regs))
		return PTR_ERR(priv->regs);

	ret = clk_get_by_index(dev, 0, &priv->clk);
	if (ret) {
		dev_err(dev, "Couldn't get LVDS PHY clk\n");
		return ret;
	}

	ret = reset_get_by_index(dev, 0, &priv->reset);
	if (ret) {
		dev_err(dev, "Couldn't get LVDS PHY reset\n");
		return ret;
	}

	return 0;
}

static const struct udevice_id aic_lvds_phy_ids[] = {
	{ .compatible = "artinchip,aic-lvds-phy-v1.0" },
	{ /* sentinel */ },
};

U_BOOT_DRIVER(aic_lvds_phy) = {
	.name		= "aic_lvds_phy",
	.id		= UCLASS_PHY,
	.of_match	= aic_lvds_phy_ids,
	.probe		= aic_lvds_phy_probe,
	.priv_auto	= sizeof(struct aic_lvds_phy),
	.ops		= &aic_lvds_phy_ops,
};
