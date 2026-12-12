// SPDX-License-Identifier: GPL-2.0+
/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 */

#include <linux/bitops.h>
#include <linux/clk.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/reset.h>

#include <linux/phy/phy.h>
#include <linux/phy/phy-lvds.h>

#define LVDS_TRX_REF_CFG		0x000
#define   IBIAS_EN			BIT(8)
#define   VREF_EN			BIT(0)
#define LVDS_TRX_RESCAL_CFG		0x004
#define   RXTERM_EN			BIT(2)
#define   RESCAL_EN			BIT(1)
#define LVDS_TRX_CFG0			0x010
#define   TX_POL_MASK			GENMASK(12, 8)
#define   TX_POL(x)			(((x) & 0x1f) << 8)
#define   TX_LANE_EN			GENMASK(4, 0)
#define LVDS_TRX_CFG1			0x014
#define   RX_POL_MASK			GENMASK(12, 8)
#define   RX_POL(x)			(((x) & 0x1f) << 8)
#define   RX_POL_DEFAULT		RX_POL(0x0)
#define   RX_LANE_EN			GENMASK(4, 0)
#define LVDS_TRX_CFG2			0x018
#define   RX_FORMAT_MASK		GENMASK(17, 16)
#define   RX_FORMAT(x)			(((x) & 0x3) << 16)
#define   CLK_DLY_TUNE_MASK		GENMASK(4, 0)
#define   CLK_DLY_TUNE_RX		0x10
#define LVDS_TRX_PLL_CFG0		0x030
#define   PLL_ICP_MASK			GENMASK(28, 24)
#define   PLL_ICP_RX			(0x1f << 24)
#define   PLL_EN			BIT(16)
#define LVDS_TRX_PLL_CFG1		0x034
#define   LDO_EN			BIT(0)
#define LVDS_TRX_PLL_STS		0x03C
#define   LOCK_STS			BIT(4)
#define   LOCK_DET_EN			BIT(2)

struct aic_lvds_phy {
	struct clk		*clk;
	struct reset_control	*reset;
	struct phy		*phy;
	struct regmap		*regs;
	int			encoding;
	u32			pol;		/* differential P/N inversion */
	bool			rescal_en;	/* RXTERM_EN + RESCAL_EN enable */
	/* RX clock-lane delay tune, selected from a DT table by the per-lane
	 * line clock that the RX controller passes via differential_clk_rate.
	 */
	const u32		*dly_table;	/* <line_clk_max dly> pairs */
	int			dly_entries;	/* number of pairs */
};

static const struct regmap_config aic_lvds_phy_regmap_config = {
	.reg_bits     = 32,
	.val_bits     = 32,
	.reg_stride   = 4,
	.max_register = 0x040,
	.name         = "lvds-phy",
};

static int aic_lvds_phy_set_mode(struct phy *phy, enum phy_mode mode,
				 int submode)
{
	struct aic_lvds_phy *lvds_phy = phy_get_drvdata(phy);

	if (mode != PHY_MODE_LVDS)
		return -EINVAL;

	lvds_phy->encoding = submode;
	return 0;
}

/*
 * RX termination and impedance calibration: off by default on TX and on
 * by default on RX. Clear explicitly when disabled to override U-Boot.
 */
static void aic_lvds_phy_set_rescal(struct aic_lvds_phy *lvds_phy)
{
	if (lvds_phy->rescal_en)
		regmap_set_bits(lvds_phy->regs, LVDS_TRX_RESCAL_CFG,
				RXTERM_EN | RESCAL_EN);
	else
		regmap_clear_bits(lvds_phy->regs, LVDS_TRX_RESCAL_CFG,
				  RXTERM_EN | RESCAL_EN);
}

static int aic_lvds_txphy_configure(struct phy *phy, union phy_configure_opts *opts)
{
	struct aic_lvds_phy *lvds_phy = phy_get_drvdata(phy);
	struct phy_configure_opts_lvds *cfg = &opts->lvds;

	/* Latch the differential P/N polarity. */
	lvds_phy->pol = cfg->polarity & 0x1f;

	regmap_set_bits(lvds_phy->regs, LVDS_TRX_REF_CFG, IBIAS_EN | VREF_EN);
	aic_lvds_phy_set_rescal(lvds_phy);
	regmap_set_bits(lvds_phy->regs, LVDS_TRX_PLL_CFG0, PLL_EN);
	regmap_set_bits(lvds_phy->regs, LVDS_TRX_PLL_CFG1, LDO_EN);

	regmap_update_bits(lvds_phy->regs, LVDS_TRX_CFG2,
			   RX_FORMAT_MASK, RX_FORMAT(lvds_phy->encoding));
	regmap_update_bits(lvds_phy->regs, LVDS_TRX_CFG0,
			   TX_POL_MASK, TX_POL(lvds_phy->pol));
	return 0;
}

static int aic_lvds_txphy_power_on(struct phy *phy)
{
	struct aic_lvds_phy *lvds_phy = phy_get_drvdata(phy);

	regmap_set_bits(lvds_phy->regs, LVDS_TRX_CFG0, TX_LANE_EN);

	return 0;
}

static int aic_lvds_txphy_power_off(struct phy *phy)
{
	struct aic_lvds_phy *lvds_phy = phy_get_drvdata(phy);

	regmap_clear_bits(lvds_phy->regs, LVDS_TRX_CFG0, TX_LANE_EN);

	return 0;
}

static int aic_lvds_phy_init(struct phy *phy)
{
	struct aic_lvds_phy *lvds_phy = phy_get_drvdata(phy);
	int ret;

	ret = clk_prepare_enable(lvds_phy->clk);
	if (ret) {
		dev_err(&phy->dev, "Couldn't enable LVDS PHY clk\n");
		return ret;
	}

	ret = reset_control_deassert(lvds_phy->reset);
	if (ret) {
		dev_err(&phy->dev, "Couldn't deassert LVDS PHY\n");
		clk_disable_unprepare(lvds_phy->clk);
		return ret;
	}

	return 0;
}

static int aic_lvds_phy_exit(struct phy *phy)
{
	struct aic_lvds_phy *lvds_phy = phy_get_drvdata(phy);

	reset_control_assert(lvds_phy->reset);
	clk_disable_unprepare(lvds_phy->clk);

	return 0;
}

static const struct phy_ops aic_lvds_txphy_ops = {
	.init		= aic_lvds_phy_init,
	.exit		= aic_lvds_phy_exit,
	.configure	= aic_lvds_txphy_configure,
	.set_mode	= aic_lvds_phy_set_mode,
	.power_on	= aic_lvds_txphy_power_on,
	.power_off	= aic_lvds_txphy_power_off,
	.owner		= THIS_MODULE,
};

/*
 * The RX clock-lane delay tune (CLK_DLY_TUNE) depends on the per-lane line
 * clock (the serial bit rate on each differential pair), so the mapping is
 * described in DT as an ascending table of intervals, each entry a pair
 * <line_clk_max_hz dly_value>; the line clock is matched against the first
 * entry whose upper bound covers it. The line clock is pixclk x7 for
 * single-link and pixclk x3.5 for dual-link (the pixels are split across the
 * two links), so the RX controller -- which knows the link mode from its
 * "phys" count and the pixel clock from its own "clock-frequency" -- computes
 * it and passes it in phy_configure_opts_lvds.differential_clk_rate.
 * d33x.dtsi carries a default table on each PHY node. This keeps the
 * tuning data maintainable without recompiling the driver.
 */
static int aic_lvds_phy_parse_dly(struct device *dev, struct aic_lvds_phy *p)
{
	struct device_node *np = dev->of_node;
	u32 *table;
	int n;

	n = of_property_count_u32_elems(np, "artinchip,clk-dly-tune");
	if (n <= 0)
		return 0;	/* no table: fall back to CLK_DLY_TUNE_RX */

	if (n % 2) {
		dev_err(dev, "clk-dly-tune table (%d cells) not a multiple of 2\n", n);
		return -EINVAL;
	}

	table = devm_kcalloc(dev, n, sizeof(*table), GFP_KERNEL);
	if (!table)
		return -ENOMEM;

	if (of_property_read_u32_array(np, "artinchip,clk-dly-tune", table, n)) {
		devm_kfree(dev, table);
		return -EINVAL;
	}

	p->dly_table = table;
	p->dly_entries = n / 2;
	return 0;
}

static u32 aic_lvds_phy_pick_dly(struct device *dev, struct aic_lvds_phy *p,
				 unsigned long line_clk)
{
	int i;

	if (!p->dly_table || !line_clk)
		return CLK_DLY_TUNE_RX;

	/* Table is ascending by line-clock upper bound; first match wins */
	for (i = 0; i < p->dly_entries; i++) {
		if (line_clk <= p->dly_table[i * 2])
			return p->dly_table[i * 2 + 1] & CLK_DLY_TUNE_MASK;
	}

	dev_warn(dev, "line clock %lu Hz out of clk-dly-tune table, use default\n",
		 line_clk);
	return CLK_DLY_TUNE_RX;
}

/*
 * "artinchip,rescal-enable": <0>/<1> override for RXTERM_EN and RESCAL_EN.
 * Absent keeps the default: disabled on TX, enabled on RX.
 */
static int aic_lvds_phy_parse_rescal(struct device *dev,
				     struct aic_lvds_phy *p, bool is_rx)
{
	u32 val;
	int ret;

	p->rescal_en = is_rx;

	ret = of_property_read_u32(dev->of_node, "artinchip,rescal-enable",
				   &val);
	if (ret == -EINVAL)
		return 0;	/* Absent: use the direction default. */
	if (ret) {
		dev_err(dev, "Couldn't read artinchip,rescal-enable: %d\n", ret);
		return ret;
	}

	if (val > 1) {
		dev_err(dev, "artinchip,rescal-enable must be 0 or 1\n");
		return -EINVAL;
	}

	p->rescal_en = val;
	return 0;
}

static int aic_lvds_rxphy_configure(struct phy *phy, union phy_configure_opts *opts)
{
	struct aic_lvds_phy *lvds_phy = phy_get_drvdata(phy);
	struct phy_configure_opts_lvds *cfg = &opts->lvds;
	unsigned int val;
	u32 dly;
	int ret;

	/* Latch the differential P/N polarity; power_on() writes it together
	 * with the lane enable.
	 */
	lvds_phy->pol = cfg->polarity & 0x1f;

	/* RX power-on sequence per HW reference design */

	/* PLL lock detect enable */
	regmap_set_bits(lvds_phy->regs, LVDS_TRX_PLL_STS, LOCK_DET_EN);

	/* Reference circuit and impedance calibration */
	regmap_set_bits(lvds_phy->regs, LVDS_TRX_REF_CFG, IBIAS_EN | VREF_EN);
	aic_lvds_phy_set_rescal(lvds_phy);

	/* PLL loop bandwidth tune + LDO, then enable the PLL */
	regmap_update_bits(lvds_phy->regs, LVDS_TRX_PLL_CFG0,
			   PLL_ICP_MASK, PLL_ICP_RX);
	regmap_set_bits(lvds_phy->regs, LVDS_TRX_PLL_CFG1, LDO_EN);
	regmap_set_bits(lvds_phy->regs, LVDS_TRX_PLL_CFG0, PLL_EN);

	/* Wait for PLL lock before further configuration */
	ret = regmap_read_poll_timeout(lvds_phy->regs, LVDS_TRX_PLL_STS, val,
				       val & LOCK_STS, 10, 5000);
	if (ret)
		dev_warn(&phy->dev, "LVDS RX PHY PLL not locked\n");

	/* RX format (VESA/JEIDA) + clock lane delay tune. The RX controller
	 * passes the per-lane line clock (pixclk x7 single-link, x3.5
	 * dual-link) in differential_clk_rate; CLK_DLY_TUNE is picked from it.
	 */
	dly = aic_lvds_phy_pick_dly(&phy->dev, lvds_phy,
				    opts->lvds.differential_clk_rate);
	regmap_update_bits(lvds_phy->regs, LVDS_TRX_CFG2,
			   RX_FORMAT_MASK | CLK_DLY_TUNE_MASK,
			   RX_FORMAT(lvds_phy->encoding) | dly);
	return 0;
}

static int aic_lvds_rxphy_power_on(struct phy *phy)
{
	struct aic_lvds_phy *lvds_phy = phy_get_drvdata(phy);

	/* RX polarity, then enable all 5 RX lanes */
	regmap_update_bits(lvds_phy->regs, LVDS_TRX_CFG1,
			   RX_POL_MASK | RX_LANE_EN,
			   RX_POL(lvds_phy->pol) | RX_LANE_EN);
	return 0;
}

static int aic_lvds_rxphy_power_off(struct phy *phy)
{
	struct aic_lvds_phy *lvds_phy = phy_get_drvdata(phy);

	regmap_clear_bits(lvds_phy->regs, LVDS_TRX_CFG1, RX_LANE_EN);
	return 0;
}

/* RX shares init/exit/set_mode with TX */
static const struct phy_ops aic_lvds_rxphy_ops = {
	.init		= aic_lvds_phy_init,
	.exit		= aic_lvds_phy_exit,
	.set_mode	= aic_lvds_phy_set_mode,
	.configure	= aic_lvds_rxphy_configure,
	.power_on	= aic_lvds_rxphy_power_on,
	.power_off	= aic_lvds_rxphy_power_off,
	.owner		= THIS_MODULE,
};

static int aic_lvds_phy_probe(struct platform_device *pdev)
{
	struct phy_provider *phy_provider;
	struct device *dev = &pdev->dev;
	struct aic_lvds_phy *lvds_phy;
	const struct phy_ops *ops;
	const char *direction;
	void __iomem *base;
	bool is_rx = false;
	int ret;

	lvds_phy = devm_kzalloc(dev, sizeof(*lvds_phy), GFP_KERNEL);
	if (!lvds_phy)
		return -ENOMEM;

	base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(base))
		return PTR_ERR(base);

	lvds_phy->regs = devm_regmap_init_mmio(dev, base,
					   &aic_lvds_phy_regmap_config);
	if (IS_ERR(lvds_phy->regs)) {
		dev_err(dev, "Couldn't create the LVDS PHY regmap\n");
		return PTR_ERR(lvds_phy->regs);
	}

	lvds_phy->reset = devm_reset_control_get(dev, NULL);
	if (IS_ERR(lvds_phy->reset)) {
		dev_err(dev, "Couldn't get LVDS PHY reset line\n");
		return PTR_ERR(lvds_phy->reset);
	}

	lvds_phy->clk = devm_clk_get(dev, NULL);
	if (IS_ERR(lvds_phy->clk)) {
		dev_err(dev, "Couldn't get the LVDS PHY clock\n");
		return PTR_ERR(lvds_phy->clk);
	}

	ret = of_property_read_string(dev->of_node, "artinchip,direction",
				      &direction);
	if (!ret && !strncmp(direction, "rx", 2))
		is_rx = true;

	ret = aic_lvds_phy_parse_rescal(dev, lvds_phy, is_rx);
	if (ret)
		return ret;

	if (is_rx) {
		ret = aic_lvds_phy_parse_dly(dev, lvds_phy);
		if (ret)
			return ret;
		ops = &aic_lvds_rxphy_ops;
	} else {
		ops = &aic_lvds_txphy_ops;
	}

	lvds_phy->phy = devm_phy_create(dev, NULL, ops);
	if (IS_ERR(lvds_phy->phy)) {
		dev_err(dev, "failed to create PHY\n");
		return PTR_ERR(lvds_phy->phy);
	}

	phy_set_drvdata(lvds_phy->phy, lvds_phy);

	phy_provider = devm_of_phy_provider_register(dev, of_phy_simple_xlate);
	if (IS_ERR(phy_provider))
		return PTR_ERR(phy_provider);

	return 0;
}

static const struct of_device_id aic_lvds_phy_of_table[] = {
	{ .compatible = "artinchip,aic-lvds-phy-v1.0" },
	{ /* sentinel */ },
};
MODULE_DEVICE_TABLE(of, aic_lvds_phy_of_table);

static struct platform_driver aic_lvds_phy_driver = {
	.probe	= aic_lvds_phy_probe,
	.driver	= {
		.name		= "aic-lvds-phy",
		.of_match_table	= aic_lvds_phy_of_table,
	},
};
module_platform_driver(aic_lvds_phy_driver);

MODULE_AUTHOR("ArtInChip Technology Co., Ltd.");
MODULE_DESCRIPTION("ArtInChip LVDS analog PHY Driver");
MODULE_LICENSE("GPL");
