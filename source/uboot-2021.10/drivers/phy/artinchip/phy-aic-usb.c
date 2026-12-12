// SPDX-License-Identifier: GPL-2.0+
/*
 * ArtInChip USB PHY driver
 *
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * This driver manages the USB PHY clock and reset resources through the
 * U-Boot generic PHY framework.  Multiple USB controllers (EHCI, OHCI,
 * UDC) may reference the same PHY from their "phys" property, e.g.
 *
 * DT layout:
 *   usbphy: phy {
 *       compatible = "artinchip,aic-usb-phy";
 *       usbphy0: usb-phy-0 {
 *           #phy-cells = <0>;
 *           aic,phy-index = <0>;
 *           clocks = <&cmu CLK_USB_PHY0>;
 *           resets = <&rst RESET_USB_PHY0>;
 *       };
 *       usbphy1: usb-phy-1 { ... };
 *   };
 *
 * Consumers reference a child node through "phys".  The child has no
 * compatible string, so generic_phy_get_by_index() falls back to the
 * parent (this) device and of_xlate() picks the PHY index from the
 * "aic,phy-index" property of the referenced child.
 */

#include <clk.h>
#include <common.h>
#include <dm.h>
#include <generic-phy.h>
#include <reset.h>
#include <dm/device_compat.h>
#include <linux/delay.h>
#include <linux/bitops.h>
#include <artinchip-syscfg.h>

#define AIC_USB_PHY_NUM	2

/* Syscfg USB PLL */
#define SYSCFG_USB_PLL_GEN			0x400
#define SYSCFG_USB_PLL_GEN_PLL_EN		BIT(16)
#define SYSCFG_USB_PLL_GEN_PLL_ICP_SHIFT	24
#define SYSCFG_USB_PLL_GEN_PLL_ICP_MASK		GENMASK(28, 24)
#define SYSCFG_USB_PLL_GEN_PLL_ICP_MAX		0x1f
#define SYSCFG_USB_PLL_ICP_DEFAULT		0x1f

/* Syscfg USB calibration resistor */
#define SYSCFG_USB_REXT(_x)			(0x48 + (_x) * 0x04)
#define SYSCFG_USB_REXT_CAL_EN			BIT(8)
#define SYSCFG_USB_REXT_CAL_VAL_MASK		GENMASK(7, 0)

#define AIC_USB_PHY_EXT_RES_PROP		"aic,ext-resistance"

struct aic_usb_phy_soc_data {
	bool has_pll;
};

struct aic_usb_phy_data {
	struct clk clk;
	struct reset_ctl reset;
	bool clk_valid;
	bool reset_valid;
	unsigned int init_count;
	unsigned int power_count;
	u32 ext_res_val;
};

struct aic_usb_phy_priv {
	struct aic_usb_phy_data data[AIC_USB_PHY_NUM];
	const struct aic_usb_phy_soc_data *soc;
	u32 phy_num;
	u32 pll_count;
	u32 pll_icp;
};

static int aic_usb_phy_pll_enable(struct aic_usb_phy_priv *priv)
{
	u32 val;

	printf("SYSCFG_USB_PLL_GEN: 0x%08x\n", syscfg_readl(SYSCFG_USB_PLL_GEN));
	if (!priv->soc->has_pll)
		return 0;

	if (priv->pll_count == 0) {
		val = syscfg_readl(SYSCFG_USB_PLL_GEN);
		/* Keep the default ICP when it is not configured */
		if (priv->pll_icp) {
			val &= ~SYSCFG_USB_PLL_GEN_PLL_ICP_MASK;
			val |= (priv->pll_icp << SYSCFG_USB_PLL_GEN_PLL_ICP_SHIFT) &
			       SYSCFG_USB_PLL_GEN_PLL_ICP_MASK;
		}
		val |= SYSCFG_USB_PLL_GEN_PLL_EN;
		if (syscfg_writel(SYSCFG_USB_PLL_GEN, val))
			return -ENODEV;
		/* Wait for the shared PLL to settle */
		udelay(100);
		printf("Setup SYSCFG_USB_PLL_GEN: 0x%08x\n", syscfg_readl(SYSCFG_USB_PLL_GEN));
	}
	priv->pll_count++;

	return 0;
}

static void aic_usb_phy_pll_disable(struct aic_usb_phy_priv *priv)
{
	u32 val;

	if (!priv->soc->has_pll || !priv->pll_count)
		return;

	if (--priv->pll_count)
		return;

	val = syscfg_readl(SYSCFG_USB_PLL_GEN);
	val &= ~SYSCFG_USB_PLL_GEN_PLL_EN;
	syscfg_writel(SYSCFG_USB_PLL_GEN, val);
}

static int aic_usb_phy_set_ext_res(u32 index, u32 ext_res_val)
{
	u32 val;
	int ret;

	val = syscfg_readl(SYSCFG_USB_REXT(index));
	if (ext_res_val) {
		val &= ~SYSCFG_USB_REXT_CAL_VAL_MASK;
		val |= ext_res_val & SYSCFG_USB_REXT_CAL_VAL_MASK;
	}
	val |= SYSCFG_USB_REXT_CAL_EN;

	ret = syscfg_writel(SYSCFG_USB_REXT(index), val);
	if (ret == 0)
		printf("Setup SYSCFG_USB_REXT(%u): 0x%08x\n", index, val);
	return ret;
}

static int aic_usb_phy_init(struct phy *phy)
{
	struct aic_usb_phy_priv *priv = dev_get_priv(phy->dev);
	struct aic_usb_phy_data *data;
	int ret;

	if (phy->id >= priv->phy_num)
		return -EINVAL;

	data = &priv->data[phy->id];

	/* Another consumer already enabled the PHY resources */
	if (data->init_count) {
		data->init_count++;
		return 0;
	}

	/* The PLL is shared by all PHYs of this controller pair */
	ret = aic_usb_phy_pll_enable(priv);
	if (ret) {
		dev_err(phy->dev, "Failed to enable USB PLL: %d\n", ret);
		return ret;
	}

	ret = aic_usb_phy_set_ext_res(phy->id, data->ext_res_val);
	if (ret) {
		dev_err(phy->dev, "Failed to set PHY%lu ext resistance: %d\n",
			phy->id, ret);
		aic_usb_phy_pll_disable(priv);
		return ret;
	}

	if (data->clk_valid) {
		ret = clk_enable(&data->clk);
		if (ret) {
			dev_err(phy->dev, "Failed to enable USB PHY clk: %d\n",
				ret);
			aic_usb_phy_pll_disable(priv);
			return ret;
		}
		/* wait USB-PHY work stable */
		udelay(200);
	}

	data->init_count = 1;
	dev_info(phy->dev, "USB PHY%lu initialized\n", phy->id);

	return 0;
}

static int aic_usb_phy_exit(struct phy *phy)
{
	struct aic_usb_phy_priv *priv = dev_get_priv(phy->dev);
	struct aic_usb_phy_data *data;

	if (phy->id >= priv->phy_num)
		return -EINVAL;

	data = &priv->data[phy->id];
	if (!data->init_count)
		return 0;

	/* Other consumers still use the PHY */
	if (--data->init_count)
		return 0;

	if (data->clk_valid)
		clk_disable(&data->clk);

	aic_usb_phy_pll_disable(priv);

	dev_info(phy->dev, "USB PHY%lu exited\n", phy->id);

	return 0;
}

static int aic_usb_phy_power_on(struct phy *phy)
{
	struct aic_usb_phy_priv *priv = dev_get_priv(phy->dev);
	struct aic_usb_phy_data *data;
	int ret;

	if (phy->id >= priv->phy_num)
		return -EINVAL;

	data = &priv->data[phy->id];

	/* Another consumer already powered on this PHY */
	if (data->power_count) {
		data->power_count++;
		return 0;
	}

	if (data->reset_valid) {
		ret = reset_deassert(&data->reset);
		if (ret) {
			dev_err(phy->dev,
				"Failed to deassert USB PHY reset: %d\n", ret);
			return ret;
		}
	}

	data->power_count = 1;

	return 0;
}

static int aic_usb_phy_power_off(struct phy *phy)
{
	struct aic_usb_phy_priv *priv = dev_get_priv(phy->dev);
	struct aic_usb_phy_data *data;

	if (phy->id >= priv->phy_num)
		return -EINVAL;

	data = &priv->data[phy->id];
	if (!data->power_count)
		return 0;

	/* Other consumers still power this PHY */
	if (--data->power_count)
		return 0;

	if (data->reset_valid)
		reset_assert(&data->reset);

	return 0;
}

static int aic_usb_phy_of_xlate(struct phy *phy,
				struct ofnode_phandle_args *args)
{
	u32 index = 0;

	/*
	 * The "phys" property of consumers references the child phy
	 * nodes.  generic_phy_get_by_index() resolves them to this
	 * container device and keeps the child node in args->node, so
	 * use its "aic,phy-index" property to identify the PHY.
	 */
	if (!ofnode_valid(args->node))
		return -EINVAL;

	ofnode_read_u32(args->node, "aic,phy-index", &index);
	if (index >= AIC_USB_PHY_NUM)
		return -EINVAL;

	phy->id = index;

	return 0;
}

static const struct phy_ops aic_usb_phy_ops = {
	.init		= aic_usb_phy_init,
	.exit		= aic_usb_phy_exit,
	.power_on	= aic_usb_phy_power_on,
	.power_off	= aic_usb_phy_power_off,
	.of_xlate	= aic_usb_phy_of_xlate,
};

static int aic_usb_phy_parse_phy(struct udevice *dev, ofnode node)
{
	struct aic_usb_phy_priv *priv = dev_get_priv(dev);
	struct aic_usb_phy_data *data;
	u32 index;
	int ret;

	if (ofnode_read_u32(node, "aic,phy-index", &index))
		index = 0;
	if (index >= AIC_USB_PHY_NUM) {
		dev_err(dev, "invalid aic,phy-index %u\n", index);
		return -EINVAL;
	}

	data = &priv->data[index];

	data->ext_res_val = 0;
	if (!ofnode_read_u32(node, AIC_USB_PHY_EXT_RES_PROP,
			     &data->ext_res_val)) {
		if (data->ext_res_val > SYSCFG_USB_REXT_CAL_VAL_MASK) {
			dev_warn(dev, "PHY%u ext resistance 0x%x exceeds 0x%x, clamp\n",
				 index, data->ext_res_val,
				 (u32)SYSCFG_USB_REXT_CAL_VAL_MASK);
			data->ext_res_val = SYSCFG_USB_REXT_CAL_VAL_MASK;
		}
	}
	dev_info(dev, "PHY%u ext resistance: 0x%02x\n", index, data->ext_res_val);

	/* The clock is optional: some PHYs only need a reset */
	ret = clk_get_by_index_nodev(node, 0, &data->clk);
	if (ret && ret != -ENOENT && ret != -ENOSYS) {
		dev_err(dev, "failed to get PHY%u clk: %d\n", index, ret);
		return ret;
	}
	data->clk_valid = !ret;

	ret = reset_get_by_index_nodev(node, 0, &data->reset);
	if (ret && ret != -ENOENT && ret != -ENOSYS) {
		dev_err(dev, "failed to get PHY%u reset: %d\n", index, ret);
		if (data->clk_valid)
			clk_free(&data->clk);
		return ret;
	}
	data->reset_valid = !ret;

	if (!data->clk_valid && !data->reset_valid) {
		dev_warn(dev, "PHY%u has neither clk nor reset\n", index);
		return -EINVAL;
	}

	if (index + 1 > priv->phy_num)
		priv->phy_num = index + 1;

	return 0;
}

static int aic_usb_phy_probe(struct udevice *dev)
{
	struct aic_usb_phy_priv *priv = dev_get_priv(dev);
	ofnode node;
	u32 icp;
	int ret;

	priv->soc = (const struct aic_usb_phy_soc_data *)
		    dev_get_driver_data(dev);
	if (!priv->soc)
		return -EINVAL;

	priv->pll_icp = 0;
	if (!ofnode_read_u32(dev_ofnode(dev), "aic,usb-pll-icp", &icp) &&
	    icp <= SYSCFG_USB_PLL_GEN_PLL_ICP_MAX)
		priv->pll_icp = icp;
	dev_info(dev, "usb-pll-icp: 0x%02x\n", priv->pll_icp);

	ofnode_for_each_subnode(node, dev_ofnode(dev)) {
		if (!ofnode_is_enabled(node))
			continue;

		ret = aic_usb_phy_parse_phy(dev, node);
		if (ret)
			return ret;
	}

	return 0;
}

static const struct aic_usb_phy_soc_data aic_usb_phy_v10_data = {
	.has_pll	= false,
};

static const struct aic_usb_phy_soc_data aic_usb_phy_v20_data = {
	.has_pll	= true,
};

static const struct udevice_id aic_usb_phy_ids[] = {
	{ .compatible = "artinchip,aic-usb-phy",
	  .data = (ulong)&aic_usb_phy_v10_data },
	{ .compatible = "artinchip,aic-usb-phy-v2.0",
	  .data = (ulong)&aic_usb_phy_v20_data },
	{ }
};

U_BOOT_DRIVER(aic_usb_phy) = {
	.name	= "aic-usb-phy",
	.id	= UCLASS_PHY,
	.of_match = aic_usb_phy_ids,
	.ops	= &aic_usb_phy_ops,
	.probe	= aic_usb_phy_probe,
	.priv_auto	= sizeof(struct aic_usb_phy_priv),
};
