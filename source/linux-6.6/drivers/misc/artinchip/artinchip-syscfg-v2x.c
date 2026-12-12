// SPDX-License-Identifier: GPL-2.0-only
/*
 * Syscfg driver of ArtInChip SoC
 *
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 * Authors:  Huahui Mai <huahui.mai@artinchip.com>
 */
#include <linux/bitfield.h>
#include <linux/clk.h>
#include <linux/err.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_net.h>
#include <linux/platform_device.h>
#include <linux/reset.h>

/* Register of Syscfg */
#define SYSCFG_LDO25_CFG			0x020
#define SYSCFG_LDO25_EN				BIT(4)

#define SYSCFG_GMAC0_CFG0			0x410
#define SYSCFG_GMAC_CFG1			0x004
#define SYSCFG_GMAC_STRIDE			0x008

/* GMAC of Syscfg V2.0 */
#define SYSCFG_GMAC_V21_RXDLY_SEL_SHIFT		18
#define SYSCFG_GMAC_V21_TXDLY_SEL_SHIFT		12
#define SYSCFG_GMAC_V21_TXCLK_DELAY_CHAIN_EN	BIT(1)
#define SYSCFG_GMAC_V21_RXCLK_DELAY_CHAIN_EN	BIT(2)
#define SYSCFG_GMAC_V21_RMII_EXTCLK_SEL		BIT(1)
#define SYSCFG_GMAC_V21_PHY_RGMII_1000M		BIT(0)

/* GMAC of Syscfg V2.1/V2.2 */
#define SYSCFG_GMAC_V13_RMII_RXCLK_INV		BIT(30)
#define SYSCFG_GMAC_V13_REFCLK_INV		BIT(29)
#define SYSCFG_GMAC_V13_RXCLK_INV		BIT(23)
#define SYSCFG_GMAC_V13_TXCLK_INV		BIT(17)
#define SYSCFG_GMAC_V13_MII_TX_SHIFT_MASK	GENMASK(23, 22)
#define SYSCFG_GMAC_V13_MII_TX_SHIFT		22
#define SYSCFG_GMAC_V13_MII_TX_SHIFT_MANUAL_EN	BIT(20)
#define SYSCFG_GMAC_V13_PHY_MII_SEL		BIT(16)
#define SYSCFG_GMAC_V13_HPROT_SW_SHIFT		8
#define SYSCFG_GMAC_V13_HPROT_SW_MASK		GENMASK(11, 8)
#define SYSCFG_GMAC_V13_HPROT_SEL_EN		BIT(6)
#define SYSCFG_GMAC_V13_PTP_REFCLK_SHIFT	4
#define SYSCFG_GMAC_V13_PTP_REFCLK_MASK		GENMASK(5, 4)
#define SYSCFG_GMAC_V13_RMII_EXTCLK_SEL		BIT(1)

struct syscfg_dev {
	void __iomem *regs;
	struct device *dev;
	struct clk *clk;
	struct reset_control *rst;
	const struct syscfg_soc_data *data;
};

struct syscfg_soc_data {
	const char *name;
	u8 gmac_num;
	void (*gmac_init)(struct syscfg_dev *syscfg, int ch);
};

static void syscfg_ldo25_enable(struct syscfg_dev *syscfg)
{
	void __iomem *reg = syscfg->regs + SYSCFG_LDO25_CFG;

	if (!of_property_read_bool(syscfg->dev->of_node, "aic,ldo25-enable"))
		return;

	writel(readl(reg) | SYSCFG_LDO25_EN, reg);
	dev_info(syscfg->dev, "LDO25 enabled\n");
}

static void syscfg_gmac_v21_init(struct syscfg_dev *syscfg, int ch)
{
	struct device_node *np0, *np1, *np;
	void __iomem *cfg0 = syscfg->regs + SYSCFG_GMAC0_CFG0 +
			     ch * SYSCFG_GMAC_STRIDE;
	s8 name[12] = "ethernet";
	phy_interface_t phy_mode;
	int tx_delay = 0;
	int rx_delay = 0;
	s32 cfg;

	np0 = of_find_node_by_name(NULL, name);
	if (!np0) {
		dev_err(syscfg->dev, "Can't find np0 in dts\n");
		return;
	}
	if (ch) {
		np1 = of_find_node_by_name(np0, name);
		if (!np1) {
			dev_err(syscfg->dev, "Can't find np0 in dts\n");
			return;
		}
		np = np1;
	} else {
		np = np0;
	}

	cfg = readl(cfg0 + SYSCFG_GMAC_CFG1);
	if (of_property_read_bool(np, "aic,ptp_clk_extclk"))
		cfg |= SYSCFG_GMAC_V21_RMII_EXTCLK_SEL;
	if (!of_property_read_u32(np, "aic,tx-delay", &tx_delay) && (tx_delay != 0))
		cfg |= SYSCFG_GMAC_V21_TXCLK_DELAY_CHAIN_EN;
	if (!of_property_read_u32(np, "aic,rx-delay", &rx_delay) && (rx_delay != 0))
		cfg |= SYSCFG_GMAC_V21_RXCLK_DELAY_CHAIN_EN;
	writel(cfg, cfg0 + SYSCFG_GMAC_CFG1);

	cfg = readl(cfg0);
	if (of_get_phy_mode(np, &phy_mode)) {
		dev_dbg(syscfg->dev, "Can't find phy-mode\n");
	} else {
		if (phy_mode == PHY_INTERFACE_MODE_GMII ||
		    phy_interface_mode_is_rgmii(phy_mode))
			cfg |= SYSCFG_GMAC_V21_PHY_RGMII_1000M;
		else
			cfg &= ~SYSCFG_GMAC_V21_PHY_RGMII_1000M;
	}

	if (of_property_read_bool(np, "aic,use_extclk"))
		cfg |= SYSCFG_GMAC_V21_RMII_EXTCLK_SEL;
	if (!of_property_read_u32(np, "aic,tx-delay", &tx_delay))
		cfg |= ((tx_delay & 0x1f) << SYSCFG_GMAC_V21_TXDLY_SEL_SHIFT);
	if (!of_property_read_u32(np, "aic,rx-delay", &rx_delay))
		cfg |= ((rx_delay & 0x1f) << SYSCFG_GMAC_V21_RXDLY_SEL_SHIFT);
	if (of_property_read_bool(np, "aic,rxclk_invert"))
		cfg |= (1 << 23);
	if (of_property_read_bool(np, "aic,txclk_invert"))
		cfg |= (1 << 17);
	writel(cfg, cfg0);

	of_node_put(np);
}

static void syscfg_gmac_v13_init(struct syscfg_dev *syscfg, int ch)
{
	struct device_node *np;
	void __iomem *cfg0 = syscfg->regs + SYSCFG_GMAC0_CFG0 +
			     ch * SYSCFG_GMAC_STRIDE;
	s8 name[12] = "ethernet";
	phy_interface_t phy_mode;
	int tx_delay = 0;
	int temp = 0;
	unsigned int idx = 0;
	s32 cfg = 0;

	np = of_find_node_by_name(NULL, name);
	while (np && idx < ch) {
		struct device_node *next = of_find_node_by_name(np, name);

		np = next;
		idx++;
	}
	if (!np) {
		dev_warn(syscfg->dev, "Can't find np%d in dts\n", ch);
		return;
	}

	cfg = readl(cfg0 + SYSCFG_GMAC_CFG1);

	if (of_get_phy_mode(np, &phy_mode)) {
		dev_dbg(syscfg->dev, "Can't find phy-mode\n");
	} else {
		if (PHY_INTERFACE_MODE_MII == phy_mode)
			cfg |= SYSCFG_GMAC_V13_PHY_MII_SEL;
		else
			cfg &= ~SYSCFG_GMAC_V13_PHY_MII_SEL;
	}
	if (!of_property_read_u32(np, "aic,mii-tx-delay", &tx_delay)) {
		cfg &= ~SYSCFG_GMAC_V13_MII_TX_SHIFT_MASK;
		cfg |= SYSCFG_GMAC_V13_MII_TX_SHIFT_MANUAL_EN;
		cfg |= ((tx_delay & 0x3) << SYSCFG_GMAC_V13_MII_TX_SHIFT);
	}

	if (!of_property_read_u32(np, "aic,ptp_refclk", &temp)) {
		cfg &= ~SYSCFG_GMAC_V13_PTP_REFCLK_MASK;
		cfg |= ((temp & 0x3) << SYSCFG_GMAC_V13_PTP_REFCLK_SHIFT);
	}

	if (!of_property_read_u32(np, "aic,hprot_sw", &temp)) {
		cfg &= ~SYSCFG_GMAC_V13_HPROT_SEL_EN;
		cfg |= SYSCFG_GMAC_V13_HPROT_SW_SHIFT;
		cfg |= ((temp & 0xf) << SYSCFG_GMAC_V13_HPROT_SW_SHIFT);
	}

	writel(cfg, cfg0 + SYSCFG_GMAC_CFG1);

	cfg = readl(cfg0);

	if (of_property_read_bool(np, "aic,use_extclk"))
		cfg |= SYSCFG_GMAC_V13_RMII_EXTCLK_SEL;
	if (of_property_read_bool(np, "aic,rxclk_invert"))
		cfg |= SYSCFG_GMAC_V13_RXCLK_INV;
	if (of_property_read_bool(np, "aic,txclk_invert"))
		cfg |= SYSCFG_GMAC_V13_TXCLK_INV;
	if (of_property_read_bool(np, "aic,rmii_rxclk_invert"))
		cfg |= SYSCFG_GMAC_V13_RMII_RXCLK_INV;
	if (of_property_read_bool(np, "aic,refclk_invert"))
		cfg |= SYSCFG_GMAC_V13_REFCLK_INV;
	writel(cfg, cfg0);

	of_node_put(np);
}

static void syscfg_gmac_init(struct syscfg_dev *syscfg)
{
	int ch;

	if (!syscfg->data->gmac_init)
		return;

	for (ch = 0; ch < syscfg->data->gmac_num; ch++)
		syscfg->data->gmac_init(syscfg, ch);
}

static const struct syscfg_soc_data syscfg_data_v20 = {
	.name		= "V2.0",
	.gmac_num	= 2,
	.gmac_init	= syscfg_gmac_v21_init,
};

static const struct syscfg_soc_data syscfg_data_v21 = {
	.name		= "V2.1",
	.gmac_num	= 3,
	.gmac_init	= syscfg_gmac_v13_init,
};

static const struct syscfg_soc_data syscfg_data_v22 = {
	.name		= "V2.2",
	.gmac_num	= 1,
	.gmac_init	= syscfg_gmac_v13_init,
};

static int syscfg_probe(struct platform_device *pdev)
{
	struct syscfg_dev *syscfg;
	int ret;

	syscfg = devm_kzalloc(&pdev->dev, sizeof(*syscfg), GFP_KERNEL);
	if (!syscfg)
		return -ENOMEM;

	syscfg->dev = &pdev->dev;
	syscfg->data = of_device_get_match_data(&pdev->dev);
	if (!syscfg->data)
		return -EINVAL;

	syscfg->regs = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(syscfg->regs))
		return PTR_ERR(syscfg->regs);

	syscfg->clk = devm_clk_get(&pdev->dev, NULL);
	if (IS_ERR(syscfg->clk))
		return dev_err_probe(&pdev->dev, PTR_ERR(syscfg->clk),
				     "no clock defined\n");

	ret = clk_prepare_enable(syscfg->clk);
	if (ret)
		return ret;

	syscfg->rst = devm_reset_control_get_optional_shared(&pdev->dev, NULL);
	if (!IS_ERR_OR_NULL(syscfg->rst))
		reset_control_deassert(syscfg->rst);

	platform_set_drvdata(pdev, syscfg);

	syscfg_ldo25_enable(syscfg);

	syscfg_gmac_init(syscfg);

	dev_info(&pdev->dev, "Artinchip Syscfg Loaded\n");

	return 0;
}

static int syscfg_remove(struct platform_device *pdev)
{
	struct syscfg_dev *syscfg = platform_get_drvdata(pdev);

	if (!IS_ERR_OR_NULL(syscfg->rst))
		reset_control_assert(syscfg->rst);
	clk_disable_unprepare(syscfg->clk);

	return 0;
}

static const struct of_device_id aic_syscfg_dt_ids[] = {
	{ .compatible = "artinchip,aic-syscfg-v2.0", .data = &syscfg_data_v20 },
	{ .compatible = "artinchip,aic-syscfg-v2.1", .data = &syscfg_data_v21 },
	{ .compatible = "artinchip,aic-syscfg-v2.2", .data = &syscfg_data_v22 },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, aic_syscfg_dt_ids);

static struct platform_driver syscfg_driver = {
	.driver		= {
		.name		= "artinchip-syscfg",
		.of_match_table	= aic_syscfg_dt_ids,
	},
	.probe		= syscfg_probe,
	.remove		= syscfg_remove,
};

static int __init syscfg_init(void)
{
	return platform_driver_register(&syscfg_driver);
}
postcore_initcall(syscfg_init);

MODULE_AUTHOR("Huahui Mai <huahui.mai@artinchip.com>");
MODULE_DESCRIPTION("Syscfg driver of ArtInChip SoC");
MODULE_LICENSE("GPL");
