// SPDX-License-Identifier: GPL-2.0+
/*
 * Copyright (C) 2025-2026 ArtInChip Technology Co., Ltd.
 * Authors:  Zixuan Zhou <zixuan.zhou@artinchip.com>
 */

#include <clk.h>
#include <common.h>
#include <dm.h>
#include <dm/device_compat.h>
#include <generic-phy.h>
#include <reset.h>
#include <asm/io.h>
#include <linux/iopoll.h>
#include <phy-mipi-dphy.h>

#define PHY_DATA_LANE_SEL_CTL		0x000
#define PHY_LANE_POL_CTL		0x004
#define PHY_HS_CLK_LANE_CTL0		0x030
#define PHY_HS_CLK_LANE_CTL1		0x034
#define PHY_HS_DATA_LANE_CTL0		0x038
#define PHY_HS_DATA_LANE_CTL1		0x03c
#define PHY_CTL2			0x108
#define PHY_STATUS			0x110
#define PHY_DPHY_LPCD_ULPS		0x11c
#define PHY_DPHY_INIT_CFG		0x130

#define PHY_CLK_LANE_POL		BIT(0)
#define PHY_DATA_LANE_POL_MASK		GENMASK(4, 1)
#define PHY_DATA_LANE_POL(x)		(((x) & 0xf) << 1)

#define PHY_HS_CLK_LANE_CTL0_TRAIL_BYPASS	BIT(31)
#define PHY_HS_CLK_LANE_CTL0_ZERO_BYPASS	BIT(23)
#define PHY_HS_CLK_LANE_CTL0_PREPARE_BYPASS	BIT(15)
#define PHY_HS_CLK_LANE_CTL0_REQUEST_BYPASS	BIT(7)

#define PHY_HS_CLK_LANE_CTL1_EXIT_BYPASS	BIT(15)
#define PHY_HS_CLK_LANE_CTL1_POST_BYPASS	BIT(7)

#define PHY_HS_TX_CLK_REQUEST_MASK	GENMASK(6, 0)
#define PHY_HS_TX_CLK_REQUEST(n)	(((n) & 0x7f) << 0)
#define PHY_HS_TX_CLK_PREPARE_MASK	GENMASK(14, 8)
#define PHY_HS_TX_CLK_PREPARE(n)	(((n) & 0x7f) << 8)
#define PHY_HS_TX_CLK_ZERO_MASK		GENMASK(21, 16)
#define PHY_HS_TX_CLK_ZERO(n)		(((n) & 0x3f) << 16)
#define PHY_HS_TX_CLK_TRAIL_MASK	GENMASK(30, 24)
#define PHY_HS_TX_CLK_TRAIL(n)		(((n) & 0x7f) << 24)
#define PHY_HS_TX_CLK_EXIT_MASK		GENMASK(12, 8)
#define PHY_HS_TX_CLK_EXIT(n)		(((n) & 0x1f) << 8)
#define PHY_HS_TX_CLK_POST_MASK		GENMASK(4, 0)
#define PHY_HS_TX_CLK_POST(n)		(((n) & 0x1f) << 0)

#define PHY_HS_DATA_LANE_CTL0_TRAIL_BYPASS	BIT(31)
#define PHY_HS_DATA_LANE_CTL0_ZERO_BYPASS	BIT(23)
#define PHY_HS_DATA_LANE_CTL0_PREPARE_BYPASS	BIT(15)
#define PHY_HS_DATA_LANE_CTL0_REQUEST_BYPASS	BIT(7)

#define PHY_HS_DATA_LANE_CTL1_SHIFT_BYPASS	BIT(19)
#define PHY_HS_DATA_LANE_CTL1_EXIT_BYPASS	BIT(7)

#define PHY_HS_TX_DATA_REQUEST_MASK	GENMASK(6, 0)
#define PHY_HS_TX_DATA_REQUEST(n)	(((n) & 0x7f) << 0)
#define PHY_HS_TX_DATA_PREPARE_MASK	GENMASK(14, 8)
#define PHY_HS_TX_DATA_PREPARE(n)	(((n) & 0x7f) << 8)
#define PHY_HS_TX_DATA_ZERO_MASK	GENMASK(21, 16)
#define PHY_HS_TX_DATA_ZERO(n)		(((n) & 0x3f) << 16)
#define PHY_HS_TX_DATA_TRAIL_MASK	GENMASK(30, 24)
#define PHY_HS_TX_DATA_TRAIL(n)		(((n) & 0x7f) << 24)
#define PHY_HS_TX_DATA_EXIT_MASK	GENMASK(4, 0)
#define PHY_HS_TX_DATA_EXIT(n)		(((n) & 0x1f) << 0)

#define PHY_CTL2_RESCAL_VAL(n)		(((n) & 0x3) << 16)
#define PHY_CTL2_RESCAL_VAL_MASK	GENMASK(17, 16)

#define PHY_STATUS_RES_CAL_OK		BIT(16)
#define PHY_STATUS_HS_RX_CAL_OK		BIT(11)

#define PHY_HS_FREQ_RANGE_MASK		GENMASK(29, 24)
#define PHY_HS_FREQ_RANGE(n)		(((n) & 0x3f) << 24)

#define PHY_DPHY_INIT_SW_EN		BIT(31)
#define PHY_DPHY_VERF_EN		BIT(4)
#define PHY_DPHY_IBIAS_EN		BIT(3)
#define PHY_DPHY_COMMON_LDO_EN		BIT(2)
#define PHY_DPHY_RESCAL_EN		BIT(1)
#define PHY_DPHY_HSRXCAL_EN		BIT(0)

#define PHY_STATUS_TIMEOUT_US		100000

struct aic_mipi_dphy {
	void __iomem *regs;
	struct clk clk;
	struct reset_ctl reset;
};

/* ns2bc - Nanoseconds to byte clock cycles */
static inline u32 ns2bc(u32 lane_mbps, int ns)
{
	return DIV_ROUND_UP(ns * lane_mbps / 8, 1000);
}

/* ns2ui - Nanoseconds to UI time periods */
static inline u32 ns2ui(u32 lane_mbps, int ns)
{
	return DIV_ROUND_UP(ns * lane_mbps, 1000);
}

static void aic_mipi_dphy_hs_calculate(u32 hsfreq_div, u32 *hsfreq_set)
{
	static const struct {
		u32 div;
		u32 value;
	} hs_clk_div[] = {
		{ 89,   0x0  }, { 99,   0x20 }, { 109,  0x40 }, { 129,  0x02 },
		{ 139,  0x22 }, { 149,  0x42 }, { 169,  0x04 }, { 179,  0x24 },
		{ 199,  0x44 }, { 219,  0x06 }, { 239,  0x26 }, { 249,  0x46 },
		{ 269,  0x08 }, { 299,  0x28 }, { 329,  0x0a }, { 359,  0x2a },
		{ 399,  0x4a }, { 449,  0x0c }, { 499,  0x2c }, { 549,  0x0e },
		{ 599,  0x2e }, { 649,  0x10 }, { 699,  0x30 }, { 749,  0x12 },
		{ 799,  0x32 }, { 849,  0x52 }, { 899,  0x72 }, { 949,  0x14 },
		{ 999,  0x34 }, { 1049, 0x54 }, { 1099, 0x74 }, { 1149, 0x16 },
		{ 1199, 0x36 }, { 1249, 0x56 }, { 1299, 0x76 }, { 1349, 0x18 },
		{ 1399, 0x38 }, { 1449, 0x58 }, { 1499, 0x78 }
	};

	u32 i, value = 0;

	for (i = 0; i < ARRAY_SIZE(hs_clk_div); ++i) {
		if (hs_clk_div[i].div >= hsfreq_div) {
			value = hs_clk_div[i].value;
			break;
		}
	}

	*hsfreq_set = value ? (value >> 1) : 0;
}

static int aic_mipi_dphy_configure(struct phy *phy, void *params)
{
	struct aic_mipi_dphy *priv = dev_get_priv(phy->dev);
	struct phy_configure_opts_mipi_dphy *config = params;
	u32 freq_div, freq_set, val;
	int ret;

	if (!config)
		return -EINVAL;

	writel(config->ln_assign, priv->regs + PHY_DATA_LANE_SEL_CTL);
	clrsetbits_le32(priv->regs + PHY_LANE_POL_CTL,
			PHY_DATA_LANE_POL_MASK | PHY_CLK_LANE_POL,
			PHY_DATA_LANE_POL(config->ln_polrs) |
			(config->clk_inv ? PHY_CLK_LANE_POL : 0));

	freq_div = config->hs_clk_rate / 1000000;
	aic_mipi_dphy_hs_calculate(freq_div, &freq_set);

	clrsetbits_le32(priv->regs + PHY_HS_DATA_LANE_CTL1,
			PHY_HS_FREQ_RANGE_MASK, PHY_HS_FREQ_RANGE(freq_set));

	setbits_le32(priv->regs + PHY_HS_DATA_LANE_CTL0,
		     PHY_HS_DATA_LANE_CTL0_REQUEST_BYPASS |
		     PHY_HS_DATA_LANE_CTL0_PREPARE_BYPASS |
		     PHY_HS_DATA_LANE_CTL0_ZERO_BYPASS |
		     PHY_HS_DATA_LANE_CTL0_TRAIL_BYPASS);
	setbits_le32(priv->regs + PHY_HS_DATA_LANE_CTL1,
		     PHY_HS_DATA_LANE_CTL1_EXIT_BYPASS |
		     PHY_HS_DATA_LANE_CTL1_SHIFT_BYPASS);
	setbits_le32(priv->regs + PHY_HS_CLK_LANE_CTL0,
		     PHY_HS_CLK_LANE_CTL0_REQUEST_BYPASS |
		     PHY_HS_CLK_LANE_CTL0_PREPARE_BYPASS |
		     PHY_HS_CLK_LANE_CTL0_ZERO_BYPASS |
		     PHY_HS_CLK_LANE_CTL0_TRAIL_BYPASS);
	setbits_le32(priv->regs + PHY_HS_CLK_LANE_CTL1,
		     PHY_HS_CLK_LANE_CTL1_EXIT_BYPASS |
		     PHY_HS_CLK_LANE_CTL1_POST_BYPASS);

	/* Data lane HS TX timing */
	clrsetbits_le32(priv->regs + PHY_HS_DATA_LANE_CTL0,
			PHY_HS_TX_DATA_REQUEST_MASK |
			PHY_HS_TX_DATA_PREPARE_MASK |
			PHY_HS_TX_DATA_ZERO_MASK |
			PHY_HS_TX_DATA_TRAIL_MASK,
			PHY_HS_TX_DATA_REQUEST(ns2bc(freq_div, 60)) |
			PHY_HS_TX_DATA_PREPARE(ns2ui(freq_div, 60)) |
			PHY_HS_TX_DATA_ZERO(ns2bc(freq_div, 140)) |
			PHY_HS_TX_DATA_TRAIL(ns2ui(freq_div, 80)));
	clrsetbits_le32(priv->regs + PHY_HS_DATA_LANE_CTL1,
			PHY_HS_TX_DATA_EXIT_MASK,
			PHY_HS_TX_DATA_EXIT(ns2bc(freq_div, 100)));

	/* Clock lane HS TX timing */
	clrsetbits_le32(priv->regs + PHY_HS_CLK_LANE_CTL0,
			PHY_HS_TX_CLK_REQUEST_MASK |
			PHY_HS_TX_CLK_PREPARE_MASK |
			PHY_HS_TX_CLK_ZERO_MASK |
			PHY_HS_TX_CLK_TRAIL_MASK,
			PHY_HS_TX_CLK_REQUEST(ns2bc(freq_div, 500)) |
			PHY_HS_TX_CLK_PREPARE(ns2ui(freq_div, 45)) |
			PHY_HS_TX_CLK_ZERO(ns2bc(freq_div, 300)) |
			PHY_HS_TX_CLK_TRAIL(ns2ui(freq_div, 80)));
	clrsetbits_le32(priv->regs + PHY_HS_CLK_LANE_CTL1,
			PHY_HS_TX_CLK_EXIT_MASK | PHY_HS_TX_CLK_POST_MASK,
			PHY_HS_TX_CLK_EXIT(ns2bc(freq_div, 100)) |
			PHY_HS_TX_CLK_POST(ns2bc(freq_div, 60) + 7));

	clrsetbits_le32(priv->regs + PHY_CTL2, PHY_CTL2_RESCAL_VAL_MASK,
			PHY_CTL2_RESCAL_VAL(2));

	setbits_le32(priv->regs + PHY_DPHY_INIT_CFG, PHY_DPHY_INIT_SW_EN);
	setbits_le32(priv->regs + PHY_DPHY_INIT_CFG,
		     PHY_DPHY_VERF_EN | PHY_DPHY_IBIAS_EN |
		     PHY_DPHY_COMMON_LDO_EN);
	udelay(10);

	writel(0x1f1f, priv->regs + PHY_DPHY_LPCD_ULPS);
	writel(0x8fffffff, priv->regs + PHY_DPHY_INIT_CFG);

	ret = readl_poll_timeout(priv->regs + PHY_STATUS, val,
				 val & (PHY_STATUS_RES_CAL_OK |
					PHY_STATUS_HS_RX_CAL_OK),
				 PHY_STATUS_TIMEOUT_US);
	if (ret)
		dev_err(phy->dev, "mipi-dphy configure timeout\n");

	return 0;
}

static int aic_mipi_dphy_init(struct phy *phy)
{
	struct aic_mipi_dphy *priv = dev_get_priv(phy->dev);
	int ret;

	ret = clk_enable(&priv->clk);
	if (ret) {
		dev_err(phy->dev, "Couldn't enable MIPI DPHY clk\n");
		return ret;
	}

	ret = reset_deassert(&priv->reset);
	if (ret) {
		dev_err(phy->dev, "Couldn't deassert MIPI DPHY\n");
		return ret;
	}

	return 0;
}

static int aic_mipi_dphy_exit(struct phy *phy)
{
	struct aic_mipi_dphy *priv = dev_get_priv(phy->dev);

	reset_assert(&priv->reset);
	clk_disable(&priv->clk);

	return 0;
}

static const struct phy_ops aic_mipi_dphy_ops = {
	.configure	= aic_mipi_dphy_configure,
	.init		= aic_mipi_dphy_init,
	.exit		= aic_mipi_dphy_exit,
};

static int aic_mipi_dphy_probe(struct udevice *dev)
{
	struct aic_mipi_dphy *priv = dev_get_priv(dev);
	int ret;

	priv->regs = (void *)dev_read_addr(dev);
	if (IS_ERR(priv->regs))
		return PTR_ERR(priv->regs);

	ret = clk_get_by_index(dev, 0, &priv->clk);
	if (ret) {
		dev_err(dev, "Couldn't get the MIPI DPHY clock\n");
		return ret;
	}

	ret = reset_get_by_index(dev, 0, &priv->reset);
	if (ret) {
		dev_err(dev, "Couldn't get the MIPI DPHY reset\n");
		return ret;
	}

	return 0;
}

static const struct udevice_id aic_mipi_dphy_ids[] = {
	{ .compatible = "artinchip,aic-mipi-dphy-v1.0" },
	{ /* sentinel */ },
};

U_BOOT_DRIVER(aic_mipi_dphy) = {
	.name		= "aic_mipi_dphy",
	.id		= UCLASS_PHY,
	.of_match	= aic_mipi_dphy_ids,
	.probe		= aic_mipi_dphy_probe,
	.priv_auto	= sizeof(struct aic_mipi_dphy),
	.ops		= &aic_mipi_dphy_ops,
};
