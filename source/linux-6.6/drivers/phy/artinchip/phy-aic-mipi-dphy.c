// SPDX-License-Identifier: GPL-2.0+
/*
 * Copyright (C) 2025-2026 ArtInChip Technology Co., Ltd.
 * Authors:  huahui <huahui.mai@artinchip.com>
 */

#include <linux/bitops.h>
#include <linux/clk.h>
#include <linux/module.h>
#include <linux/of_address.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/reset.h>

#include <linux/phy/phy.h>
#include <linux/phy/phy-mipi-dphy.h>

#define PHY_DATA_LANE_SEL_CTL		0x000
#define PHY_LANE_POL_CTL		0x004
#define PHY_HS_CLK_LANE_CTL0		0x030
#define PHY_HS_CLK_LANE_CTL1		0x034
#define PHY_HS_DATA_LANE_CTL0		0x038
#define PHY_HS_DATA_LANE_CTL1		0x03c
#define PHY_CLK_LANE_CTL0		0x040
#define PHY_CLK_LANE_CTL1		0x044
#define PHY_CLK_LANE_STA		0x070
#define PHY_CTL2			0x108
#define PHY_STATUS			0x110
#define PHY_DPHY_LPCD_ULPS		0x11c
#define PHY_DPHY_INIT_CFG		0x130
#define PHY_PRBSC_CTRL0			0xF10
#define PHY_PRBSC_CTRL1			0xF14
#define PHY_PRBSC_CTRL2			0xF18
#define PHY_PRBSC_CTRL3			0xF1C

#define PHY_CLK_LANE_POL		BIT(0)
#define PHY_DATA_LANE_POL_MASK		GENMASK(4, 1)
#define PHY_DATA_LANE_POL(x)		(((x) & 0xf) << 1)

#define PHY_HS_CLK_LANE_CTL0_TRAIL_BYPASS	BIT(31)
#define PHY_HS_CLK_LANE_CTL0_ZERO_BYPASS	BIT(23)
#define PHY_HS_CLK_LANE_CTL0_PREPARE_BYPASS	BIT(15)
#define PHY_HS_CLK_LANE_CTL0_REQUEST_BYPASS	BIT(7)

#define PHY_HS_RX_CLK_MISSFORCE			BIT(19)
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
#define PHY_HS_TX_CLK_SHIFT_MASK	GENMASK(18, 16)
#define PHY_HS_TX_CLK_SHIFT(n)		(((n) & 0x7) << 16)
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

struct aic_dphy {
	struct clk *clk;
	struct reset_control			*reset;
	struct phy				*phy;
	struct phy_configure_opts_mipi_dphy	config;
	struct regmap				*regs;
};

static const struct regmap_config aic_dphy_regmap_config = {
	.reg_bits = 32,
	.val_bits = 32,
	.reg_stride = 4,
	.max_register = 0x1000,
	.name = "mipi-dphy",
};

/*
 * ns2bc - Nanoseconds to byte clock cycles
 */
static inline unsigned int ns2bc(unsigned int lane_mbps, int ns)
{
	return DIV_ROUND_UP(ns * lane_mbps / 8, 1000);
}

/*
 * ns2ui - Nanoseconds to UI time periods
 */
static inline unsigned int ns2ui(unsigned int lane_mbps, int ns)
{
	return DIV_ROUND_UP(ns * lane_mbps, 1000);
}

static void aic_dphy_hs_calculate(u32 hsfreq_div, u32 *hsfreq_set)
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

static void aic_dphy_prbs_enable(struct aic_dphy *dphy, bool enable)
{
	u32 val = enable ? 1 : 0;

	regmap_write(dphy->regs, PHY_PRBSC_CTRL0, val);
	regmap_write(dphy->regs, PHY_PRBSC_CTRL1, val);
	regmap_write(dphy->regs, PHY_PRBSC_CTRL2, val);
	regmap_write(dphy->regs, PHY_PRBSC_CTRL3, val);
}

static int aic_dphy_tx_configure(struct phy *phy, union phy_configure_opts *opts)
{
	struct aic_dphy *dphy = phy_get_drvdata(phy);
	struct phy_configure_opts_mipi_dphy *config = &opts->mipi_dphy;
	u32 freq_div, freq_set;
	int ret = 0;
	u32 val;

	memcpy(&dphy->config, config, sizeof(dphy->config));

	regmap_write(dphy->regs, PHY_DATA_LANE_SEL_CTL, config->ln_assign);
	regmap_update_bits(dphy->regs, PHY_LANE_POL_CTL,
			   PHY_DATA_LANE_POL_MASK | PHY_CLK_LANE_POL,
			   PHY_DATA_LANE_POL(config->ln_polrs) |
			   (config->clk_inv ? PHY_CLK_LANE_POL : 0));

	freq_div = config->hs_clk_rate / 1000000;
	aic_dphy_hs_calculate(freq_div, &freq_set);

	regmap_update_bits(dphy->regs, PHY_HS_DATA_LANE_CTL1,
			   PHY_HS_FREQ_RANGE_MASK,
			   PHY_HS_FREQ_RANGE(freq_set));

	regmap_set_bits(dphy->regs, PHY_HS_DATA_LANE_CTL0,
			PHY_HS_DATA_LANE_CTL0_REQUEST_BYPASS |
			PHY_HS_DATA_LANE_CTL0_PREPARE_BYPASS |
			PHY_HS_DATA_LANE_CTL0_ZERO_BYPASS |
			PHY_HS_DATA_LANE_CTL0_TRAIL_BYPASS);
	regmap_set_bits(dphy->regs, PHY_HS_DATA_LANE_CTL1,
			PHY_HS_DATA_LANE_CTL1_EXIT_BYPASS |
			PHY_HS_DATA_LANE_CTL1_SHIFT_BYPASS);
	regmap_set_bits(dphy->regs, PHY_HS_CLK_LANE_CTL0,
			PHY_HS_CLK_LANE_CTL0_REQUEST_BYPASS |
			PHY_HS_CLK_LANE_CTL0_PREPARE_BYPASS |
			PHY_HS_CLK_LANE_CTL0_ZERO_BYPASS |
			PHY_HS_CLK_LANE_CTL0_TRAIL_BYPASS);
	regmap_set_bits(dphy->regs, PHY_HS_CLK_LANE_CTL1,
			PHY_HS_CLK_LANE_CTL1_EXIT_BYPASS |
			PHY_HS_CLK_LANE_CTL1_POST_BYPASS);

	/* Data lane HS TX timing */
	regmap_update_bits(dphy->regs, PHY_HS_DATA_LANE_CTL0,
			   PHY_HS_TX_DATA_REQUEST_MASK |
			   PHY_HS_TX_DATA_PREPARE_MASK |
			   PHY_HS_TX_DATA_ZERO_MASK |
			   PHY_HS_TX_DATA_TRAIL_MASK,
			   PHY_HS_TX_DATA_REQUEST(ns2bc(freq_div, 60)) |
			   PHY_HS_TX_DATA_PREPARE(ns2ui(freq_div, 60)) |
			   PHY_HS_TX_DATA_ZERO(ns2bc(freq_div, 140)) |
			   PHY_HS_TX_DATA_TRAIL(ns2ui(freq_div, 80)));
	regmap_update_bits(dphy->regs, PHY_HS_DATA_LANE_CTL1,
			   PHY_HS_TX_DATA_EXIT_MASK,
			   PHY_HS_TX_DATA_EXIT(ns2bc(freq_div, 100)));

	/* Clock lane HS TX timing */
	regmap_update_bits(dphy->regs, PHY_HS_CLK_LANE_CTL0,
			   PHY_HS_TX_CLK_REQUEST_MASK |
			   PHY_HS_TX_CLK_PREPARE_MASK |
			   PHY_HS_TX_CLK_ZERO_MASK |
			   PHY_HS_TX_CLK_TRAIL_MASK,
			   PHY_HS_TX_CLK_REQUEST(ns2bc(freq_div, 60)) |
			   PHY_HS_TX_CLK_PREPARE(ns2ui(freq_div, 45)) |
			   PHY_HS_TX_CLK_ZERO(ns2bc(freq_div, 300)) |
			   PHY_HS_TX_CLK_TRAIL(ns2ui(freq_div, 80)));
	regmap_update_bits(dphy->regs, PHY_HS_CLK_LANE_CTL1,
			   PHY_HS_TX_CLK_EXIT_MASK | PHY_HS_TX_CLK_POST_MASK,
			   PHY_HS_TX_CLK_EXIT(ns2bc(freq_div, 100)) |
			   PHY_HS_TX_CLK_POST(ns2bc(freq_div, 60) + 7));

	regmap_update_bits(dphy->regs, PHY_CTL2,
			   PHY_CTL2_RESCAL_VAL_MASK,
			   PHY_CTL2_RESCAL_VAL(2));

	regmap_set_bits(dphy->regs, PHY_DPHY_INIT_CFG, PHY_DPHY_INIT_SW_EN);
	regmap_set_bits(dphy->regs, PHY_DPHY_INIT_CFG,
			PHY_DPHY_VERF_EN | PHY_DPHY_IBIAS_EN | PHY_DPHY_COMMON_LDO_EN);
	udelay(10);

	regmap_write(dphy->regs, PHY_DPHY_LPCD_ULPS, 0x1f1f);
	regmap_write(dphy->regs, PHY_DPHY_INIT_CFG, 0x8fffffff);

	ret = regmap_read_poll_timeout(dphy->regs, PHY_STATUS, val,
				       val & (PHY_STATUS_RES_CAL_OK | PHY_STATUS_HS_RX_CAL_OK),
				       1000, PHY_STATUS_TIMEOUT_US);
	if (ret)
		dev_err(&phy->dev, "mipi-dphy configure timeout\n");

	return 0;
}

static int aic_dphy_rx_configure(struct phy *phy, union phy_configure_opts *opts)
{
	struct aic_dphy *dphy = phy_get_drvdata(phy);
	struct phy_configure_opts_mipi_dphy *config = &opts->mipi_dphy;
	int ret = 0;
	u32 val;

	memcpy(&dphy->config, config, sizeof(dphy->config));

	aic_dphy_prbs_enable(dphy, true);

	regmap_update_bits(dphy->regs, PHY_CTL2,
			   PHY_CTL2_RESCAL_VAL_MASK,
			   PHY_CTL2_RESCAL_VAL(2));

	regmap_set_bits(dphy->regs, PHY_DPHY_INIT_CFG, PHY_DPHY_INIT_SW_EN);
	regmap_set_bits(dphy->regs, PHY_DPHY_INIT_CFG,
			PHY_DPHY_VERF_EN | PHY_DPHY_IBIAS_EN | PHY_DPHY_COMMON_LDO_EN);
	udelay(10);

	regmap_write(dphy->regs, PHY_DPHY_INIT_CFG, 0x8fffffff);

	ret = regmap_read_poll_timeout(dphy->regs, PHY_STATUS, val,
				       val & (PHY_STATUS_RES_CAL_OK | PHY_STATUS_HS_RX_CAL_OK),
				       1000, PHY_STATUS_TIMEOUT_US);
	if (ret)
		dev_err(&phy->dev, "mipi-dphy configure timeout\n");

	/* Program the LPCD/ULPS lane enables AFTER the HS-RX calibration completes.
	 * Use the empirically verified known-good value 0x1f1f (captured from a
	 * configuration that was actually receiving frames), not 0x1f00. The low
	 * bits[4:0]=0x1f are the per-lane (clk + 4 data) LP-command-detect /
	 * HS-entry enables; without them the data lanes never leave STOP, the DSI
	 * core decodes no SOT and no frame is ever produced.
	 */
	regmap_write(dphy->regs, PHY_DPHY_LPCD_ULPS, 0x1f1f);

	regmap_write(dphy->regs, PHY_CLK_LANE_CTL1, 0x40);
	aic_dphy_prbs_enable(dphy, false);
	return 0;
}

static int aic_dphy_init(struct phy *phy)
{
	struct aic_dphy *dphy = phy_get_drvdata(phy);
	int ret = 0;

	ret = clk_prepare_enable(dphy->clk);
	if (ret) {
		dev_err(&phy->dev, "Couldn't enable DPHY clk\n");
		reset_control_assert(dphy->reset);
		return ret;
	}

	ret = reset_control_deassert(dphy->reset);
	if (ret) {
		dev_err(&phy->dev, "Couldn't deassert DPHY\n");
		return ret;
	}

	return 0;
}

static int aic_dphy_tx_init(struct phy *phy)
{
	return aic_dphy_init(phy);
}

static int aic_dphy_rx_init(struct phy *phy)
{
	int ret = 0;

	ret = aic_dphy_init(phy);
	if (ret)
		return ret;


	return ret;
}

static int aic_dphy_exit(struct phy *phy)
{
	struct aic_dphy *dphy = phy_get_drvdata(phy);

	reset_control_assert(dphy->reset);
	clk_disable_unprepare(dphy->clk);

	return 0;
}

static int aic_dphy_rx_validate(struct phy *phy, enum phy_mode mode, int submode,
				union phy_configure_opts *opts)
{
#ifdef CONFIG_VIDEO_ARTINCHIP_CSI_V10
	struct aic_dphy *dphy = phy_get_drvdata(phy);
	int ret = 0, val = 0;

	ret = regmap_read_poll_timeout(dphy->regs, PHY_CLK_LANE_STA, val,
				       (val & 0x3) == 0x3,
				       1000, PHY_STATUS_TIMEOUT_US);
	if (ret)
		dev_err(&phy->dev, "failed to wait PHY LANE status\n");
	return ret;
#else
	return 0;
#endif
}

static const struct phy_ops aic_dphy_tx_ops = {
	.configure	= aic_dphy_tx_configure,
	.init		= aic_dphy_tx_init,
	.exit		= aic_dphy_exit,
	.owner		= THIS_MODULE,
};

static const struct phy_ops aic_dphy_rx_ops = {
	.configure	= aic_dphy_rx_configure,
	.validate	= aic_dphy_rx_validate,
	.init		= aic_dphy_rx_init,
	.exit		= aic_dphy_exit,
	.owner		= THIS_MODULE,
};

static int aic_dphy_probe(struct platform_device *pdev)
{
	struct phy_provider *phy_provider = NULL;
	struct device *dev = &pdev->dev;
	struct aic_dphy *dphy = NULL;
	const struct phy_ops *ops;
	void __iomem *base = NULL;
	const char *direction;
	bool is_rx = false;
	int ret = 0;

	dphy = devm_kzalloc(dev, sizeof(*dphy), GFP_KERNEL);
	if (!dphy)
		return -ENOMEM;

	base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(base))
		return PTR_ERR(base);

	dphy->regs = devm_regmap_init_mmio(dev, base,
					     &aic_dphy_regmap_config);
	if (IS_ERR(dphy->regs)) {
		dev_err(dev, "Couldn't create the DPHY regmap\n");
		return PTR_ERR(dphy->regs);
	}

	dphy->reset = devm_reset_control_get(dev, NULL);
	if (IS_ERR(dphy->reset)) {
		dev_err(dev, "Couldn't get DPHY reset line\n");
		return PTR_ERR(dphy->reset);
	}

	dphy->clk = devm_clk_get(dev, NULL);
	if (IS_ERR(dphy->clk)) {
		dev_err(dev, "Couldn't get the DPHY clock\n");
		return PTR_ERR(dphy->clk);
	}

	ret = of_property_read_string(pdev->dev.of_node, "artinchip,direction",
				      &direction);
	if (!ret && !strncmp(direction, "rx", 2))
		is_rx = true;

	if (is_rx)
		ops = &aic_dphy_rx_ops;
	else
		ops = &aic_dphy_tx_ops;

	dphy->phy = devm_phy_create(dev, NULL, ops);
	if (IS_ERR(dphy->phy)) {
		dev_err(dev, "failed to create PHY\n");
		return PTR_ERR(dphy->phy);
	}

	phy_set_drvdata(dphy->phy, dphy);

	phy_provider = devm_of_phy_provider_register(dev, of_phy_simple_xlate);
	if (IS_ERR(phy_provider))
		return PTR_ERR(phy_provider);

	return 0;
}

static const struct of_device_id aic_dphy_of_table[] = {
	{
		.compatible = "artinchip,aic-mipi-dphy-v1.0",
	},
	{ /* sentinel */ },
};
MODULE_DEVICE_TABLE(of, aic_dphy_of_table);

static struct platform_driver aic_dphy_driver = {
	.probe	= aic_dphy_probe,
	.driver	= {
		.name		= "aic-mipi-dphy",
		.of_match_table	= aic_dphy_of_table,
	},
};
module_platform_driver(aic_dphy_driver);

MODULE_AUTHOR("Huahui Mai <huahui.mai@artinchip.com>");
MODULE_DESCRIPTION("ArtInChip MIPI D-PHY Driver");
MODULE_LICENSE("GPL");
