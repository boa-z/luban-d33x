// SPDX-License-Identifier: GPL-2.0+
/*
 * ArtInChip USB PHY driver
 *
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * This driver manages USB PHY clock and reset resources through the
 * Linux PHY framework. When multiple USB controllers (EHCI, OHCI, UDC)
 * share the same PHY, the PHY framework's built-in reference counting
 * ensures that the PHY clock/reset are enabled when at least one
 * consumer is active, and disabled only when all consumers release.
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/phy/phy.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/reset.h>

#define SYSCFG_USB_PLL_GEN			0x400
#define SYSCFG_USB_PLL_GEN_PLL_EN		BIT(16)
#define SYSCFG_USB_PLL_GEN_PLL_ICP_SHIFT	24
#define SYSCFG_USB_PLL_GEN_PLL_ICP_MASK		GENMASK(28, 24)
#define SYSCFG_USB_PLL_GEN_PLL_ICP_MAX		0x1f
#define SYSCFG_USB_PLL_GEN_PLL_ICP(_x) \
	(((_x) << SYSCFG_USB_PLL_GEN_PLL_ICP_SHIFT) & \
	 SYSCFG_USB_PLL_GEN_PLL_ICP_MASK)

/* Syscfg USB calibration resistor */
#define SYSCFG_USB_REXT(_x)			(0x48 + (_x) * 0x04)
#define SYSCFG_USB_REXT_CAL_EN			BIT(8)
#define SYSCFG_USB_REXT_CAL_VAL_MASK		GENMASK(7, 0)

#define AIC_USB_PHY_EXT_RES_PROP		"aic,ext-resistance"

struct aic_usb_phy_priv {
	struct device	*dev;
	struct regmap	*syscfg;
	struct mutex	lock;
	bool		usb_has_pll;
	u32		usb_pll_icp;
	u32		usb_pll_init_cnt;
};

struct aic_usb_phy {
	u32			phy_index;
	u32			ext_res_val;
	struct clk		*clk;
	struct reset_control	*reset;
	struct phy		*phy;
	struct aic_usb_phy_priv	*phy_priv;
};

static int aic_usb_phy_setup_pll(struct aic_usb_phy_priv *phy_priv)
{
	u32 val = 0;
	int ret = 0;

	if (!phy_priv->usb_has_pll)
		return 0;

	mutex_lock(&phy_priv->lock);
	if (phy_priv->usb_pll_init_cnt == 0) {
		ret = regmap_read(phy_priv->syscfg, SYSCFG_USB_PLL_GEN, &val);
		if (ret)
			goto out;
		/* Keep the default ICP when it is not configured */
		if (phy_priv->usb_pll_icp) {
			val &= ~SYSCFG_USB_PLL_GEN_PLL_ICP_MASK;
			val |= SYSCFG_USB_PLL_GEN_PLL_ICP(phy_priv->usb_pll_icp);
		}
		val |= SYSCFG_USB_PLL_GEN_PLL_EN;
		ret = regmap_write(phy_priv->syscfg, SYSCFG_USB_PLL_GEN, val);
		if (ret)
			goto out;
	}
	phy_priv->usb_pll_init_cnt++;
out:
	mutex_unlock(&phy_priv->lock);

	return ret;
}

static void aic_usb_phy_disable_pll(struct aic_usb_phy_priv *phy_priv)
{
	u32 val = 0;
	int ret;

	if (!phy_priv->usb_has_pll)
		return;

	mutex_lock(&phy_priv->lock);
	if (phy_priv->usb_pll_init_cnt == 0)
		goto out;

	phy_priv->usb_pll_init_cnt--;
	if (phy_priv->usb_pll_init_cnt == 0) {
		ret = regmap_read(phy_priv->syscfg, SYSCFG_USB_PLL_GEN, &val);
		if (ret) {
			dev_err(phy_priv->dev, "Failed to read USB PLL: %d\n", ret);
			goto out;
		}
		val &= ~SYSCFG_USB_PLL_GEN_PLL_EN;
		ret = regmap_write(phy_priv->syscfg, SYSCFG_USB_PLL_GEN, val);
		if (ret) {
			dev_err(phy_priv->dev, "Failed to disable USB PLL: %d\n", ret);
			goto out;
		}
	}
out:
	mutex_unlock(&phy_priv->lock);
}

/*
 * Configure the calibration resistor of one PHY.  usbphy0 uses
 * SYSCFG 0x48 and usbphy1 uses SYSCFG 0x4C; future PHYs follow the
 * same 4-byte stride.  If no value is configured, keep the default
 * value and still enable the calibration resistor.
 */
static int aic_usb_phy_set_ext_res(struct aic_usb_phy *uphy)
{
	struct aic_usb_phy_priv *phy_priv = uphy->phy_priv;
	u32 val;
	int ret;

	if (!phy_priv->syscfg) {
		dev_err(phy_priv->dev, "No syscfg for USB PHY%d calibration\n",
			uphy->phy_index);
		return -ENODEV;
	}

	ret = regmap_read(phy_priv->syscfg, SYSCFG_USB_REXT(uphy->phy_index),
			  &val);
	if (ret)
		return ret;

	if (uphy->ext_res_val) {
		val &= ~SYSCFG_USB_REXT_CAL_VAL_MASK;
		val |= uphy->ext_res_val & SYSCFG_USB_REXT_CAL_VAL_MASK;
	}
	val |= SYSCFG_USB_REXT_CAL_EN;

	return regmap_write(phy_priv->syscfg, SYSCFG_USB_REXT(uphy->phy_index),
			    val);
}

static int aic_usb_phy_init(struct phy *phy)
{
	struct aic_usb_phy *uphy = phy_get_drvdata(phy);
	int ret;

	ret = aic_usb_phy_setup_pll(uphy->phy_priv);
	if (ret)
		return ret;

	ret = aic_usb_phy_set_ext_res(uphy);
	if (ret) {
		dev_err(&phy->dev, "Failed to set USB PHY ext res: %d\n",
			ret);
		goto out;
	}

	ret = clk_prepare_enable(uphy->clk);
	if (ret) {
		dev_err(&phy->dev, "Failed to enable USB PHY clk: %d\n",
			ret);
		goto out;
	}
	return 0;
out:
	aic_usb_phy_disable_pll(uphy->phy_priv);
	return ret;
}

static int aic_usb_phy_exit(struct phy *phy)
{
	struct aic_usb_phy *uphy = phy_get_drvdata(phy);

	clk_disable_unprepare(uphy->clk);
	aic_usb_phy_disable_pll(uphy->phy_priv);

	dev_info(&phy->dev, "USB PHY%d exited\n", uphy->phy_index);

	return 0;
}

static int aic_usb_phy_power_on(struct phy *phy)
{
	struct aic_usb_phy *uphy = phy_get_drvdata(phy);
	int ret;

	ret = reset_control_deassert(uphy->reset);
	if (ret)
		dev_err(&phy->dev, "Failed to deassert USB PHY reset: %d\n",
			ret);

	return ret;
}

static int aic_usb_phy_power_off(struct phy *phy)
{
	struct aic_usb_phy *uphy = phy_get_drvdata(phy);

	reset_control_assert(uphy->reset);
	return 0;
}

static const struct phy_ops aic_usb_phy_ops = {
	.init		= aic_usb_phy_init,
	.exit		= aic_usb_phy_exit,
	.power_on	= aic_usb_phy_power_on,
	.power_off	= aic_usb_phy_power_off,
	.owner		= THIS_MODULE,
};

static void aic_clk_put(void *clk)
{
	clk_put(clk);
}

static void aic_reset_control_put(void *reset)
{
	reset_control_put(reset);
}

static int aic_usb_phy_probe_child(struct device *dev,
				   struct device_node *child,
				   struct aic_usb_phy_priv *phy_priv)
{
	struct aic_usb_phy *uphy;
	int ret;

	uphy = devm_kzalloc(dev, sizeof(*uphy), GFP_KERNEL);
	if (!uphy)
		return -ENOMEM;

	/* Read optional PHY index from device tree */
	if (of_property_read_u32(child, "aic,phy-index",
				 &uphy->phy_index))
		uphy->phy_index = 0;

	uphy->ext_res_val = 0;
	if (!of_property_read_u32(child, AIC_USB_PHY_EXT_RES_PROP,
				  &uphy->ext_res_val)) {
		if (uphy->ext_res_val > SYSCFG_USB_REXT_CAL_VAL_MASK) {
			dev_warn(dev, "PHY%d ext resistance 0x%x exceeds 0x%x, clamp\n",
				 uphy->phy_index, uphy->ext_res_val,
				 (u32)SYSCFG_USB_REXT_CAL_VAL_MASK);
			uphy->ext_res_val = SYSCFG_USB_REXT_CAL_VAL_MASK;
		}
	}
	dev_info(dev, "USB PHY%d ext resistance: 0x%02x\n", uphy->phy_index,
		 uphy->ext_res_val);

	uphy->clk = of_clk_get_by_name(child, "phyclk");
	if (IS_ERR(uphy->clk)) {
		/* Fall back to getting clock by index */
		uphy->clk = of_clk_get(child, 0);
	}
	if (IS_ERR(uphy->clk)) {
		ret = PTR_ERR(uphy->clk);
		if (ret == -EPROBE_DEFER)
			return ret;
		/* Clock is optional - some PHYs only need reset */
		uphy->clk = NULL;
	}

	/* Register devm cleanup for clock so it's released on any failure */
	if (uphy->clk) {
		ret = devm_add_action_or_reset(dev, aic_clk_put, uphy->clk);
		if (ret)
			return ret;
	}

	uphy->reset = of_reset_control_get_shared_by_index(child, 0);
	if (IS_ERR(uphy->reset)) {
		ret = PTR_ERR(uphy->reset);
		if (ret != -EPROBE_DEFER)
			dev_err(dev, "Failed to get PHY reset for %pOF: %d\n",
				child, ret);
		return ret;
	}

	/* Register devm cleanup for reset so it's released on any failure */
	ret = devm_add_action_or_reset(dev, aic_reset_control_put, uphy->reset);
	if (ret)
		return ret;

	uphy->phy = devm_phy_create(dev, child, &aic_usb_phy_ops);
	if (IS_ERR(uphy->phy)) {
		dev_err(dev, "Failed to create PHY for %pOF\n", child);
		return PTR_ERR(uphy->phy);
	}

	phy_set_drvdata(uphy->phy, uphy);
	uphy->phy_priv = phy_priv;

	dev_info(dev, "USB PHY%d registered\n", uphy->phy_index);

	return 0;
}

static int aic_usb_phy_probe(struct platform_device *pdev)
{
	struct aic_usb_phy_priv *phy_priv;
	struct device *dev = &pdev->dev;
	struct phy_provider *provider;
	struct device_node *child;
	int ret;
	u32 val;

	phy_priv = devm_kzalloc(dev, sizeof(*phy_priv), GFP_KERNEL);
	if (!phy_priv)
		return -ENOMEM;

	mutex_init(&phy_priv->lock);

	phy_priv->usb_has_pll = false;
	if (of_device_is_compatible(dev->of_node, "artinchip,aic-usb-phy-v2.0"))
		phy_priv->usb_has_pll = true;

	if (phy_priv->usb_has_pll) {
		phy_priv->usb_pll_icp = 0;
		ret = of_property_read_u32(dev->of_node, "aic,usb-pll-icp", &val);
		if (!ret) {
			if (val > SYSCFG_USB_PLL_GEN_PLL_ICP_MAX) {
				dev_warn(dev, "usb pll icp is too large: %u, limited to %u\n",
					 val, SYSCFG_USB_PLL_GEN_PLL_ICP_MAX);
				val = SYSCFG_USB_PLL_GEN_PLL_ICP_MAX;
			}
			phy_priv->usb_pll_icp = val;
		}
	}
	phy_priv->dev = dev;

	for_each_available_child_of_node(dev->of_node, child) {
		ret = aic_usb_phy_probe_child(dev, child, phy_priv);
		if (ret) {
			of_node_put(child);
			return ret;
		}
	}

	phy_priv->syscfg =
		syscon_regmap_lookup_by_phandle(dev->of_node,
						"aic,syscfg");
	if (IS_ERR(phy_priv->syscfg)) {
		dev_err(dev, "No syscfg for USB PHY\n");
		return PTR_ERR(phy_priv->syscfg);
	}

	/* Register provider once for all child PHYs */
	provider = devm_of_phy_provider_register(dev, of_phy_simple_xlate);
	return PTR_ERR_OR_ZERO(provider);
}

static const struct of_device_id aic_usb_phy_of_match[] = {
	{ .compatible = "artinchip,aic-usb-phy" },
	{ .compatible = "artinchip,aic-usb-phy-v2.0" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, aic_usb_phy_of_match);

static struct platform_driver aic_usb_phy_driver = {
	.probe	= aic_usb_phy_probe,
	.driver	= {
		.name		= "aic-usb-phy",
		.of_match_table	= aic_usb_phy_of_match,
	},
};
module_platform_driver(aic_usb_phy_driver);

MODULE_AUTHOR("ArtInChip Technology Co., Ltd.");
MODULE_DESCRIPTION("ArtInChip USB PHY Driver");
MODULE_LICENSE("GPL");
