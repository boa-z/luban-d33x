// SPDX-License-Identifier: GPL-2.0+
/*
 * Copyright (C) 2015 Alexey Brodkin <abrodkin@synopsys.com>
 */

#include <common.h>
#include <clk.h>
#include <log.h>
#include <dm.h>
#include <dm/device_compat.h>
#include <dm/device-internal.h>
#include <dm/devres.h>
#include <dm/lists.h>
#include <dm/ofnode.h>
#include <dm/uclass-internal.h>
#include <generic-phy.h>
#include <reset.h>
#include <asm/io.h>
#include <linux/delay.h>
#include "ehci.h"
#include <power/regulator.h>

/*
 * Even though here we don't explicitly use "struct ehci_ctrl"
 * ehci_register() expects it to be the first thing that resides in
 * device's private data.
 */

#define AIC_USB_PHY_MAX	2

struct generic_ehci {
	struct ehci_ctrl ctrl;
	struct clk *clocks;
	struct reset_ctl *resets;
	struct phy phys[AIC_USB_PHY_MAX];
	struct udevice *ohci_dev;
#ifdef CONFIG_DM_REGULATOR
	struct udevice *vbus_supply;
#endif
	int clock_count;
	int reset_count;
	int phy_count;
	int phy_init_count;
	u32 txpreempamptune;
	u32 txvreftune;
};

#ifdef CONFIG_DM_REGULATOR
static int ehci_enable_vbus_supply(struct udevice *dev)
{
	struct generic_ehci *priv = dev_get_priv(dev);
	int ret;

	ret = device_get_supply_regulator(dev, "vbus-supply",
					  &priv->vbus_supply);
	if (ret && ret != -ENOENT)
		return ret;

	if (priv->vbus_supply) {
		ret = regulator_set_enable(priv->vbus_supply, true);
		if (ret) {
			dev_err(dev, "Error enabling VBUS supply\n");
			return ret;
		}
	} else {
		dev_dbg(dev, "No vbus supply\n");
	}

	return 0;
}

static int ehci_disable_vbus_supply(struct generic_ehci *priv)
{
	if (priv->vbus_supply)
		return regulator_set_enable(priv->vbus_supply, false);
	else
		return 0;
}
#else
static int ehci_enable_vbus_supply(struct udevice *dev)
{
	return 0;
}

static int ehci_disable_vbus_supply(struct generic_ehci *priv)
{
	return 0;
}
#endif

#define USB_HOST_CTRL_REG_OFFSE 0x800
#define ULPI_BYPASS_EN 0x1
#define PHY_TYPE_ULPI 0
#define PHY_TYPE_UTMI 1

static void aic_ehci_set_phy_type(struct ehci_hccr *hccr, int phy_type)
{
	u32 val = 0;
	unsigned long regs = (unsigned long)hccr;

	val = ehci_readl((void *)(regs + USB_HOST_CTRL_REG_OFFSE));

	if (phy_type == PHY_TYPE_ULPI) {
		ehci_writel((void *)(regs + USB_HOST_CTRL_REG_OFFSE),
			    val & ~ULPI_BYPASS_EN);
	} else {
		ehci_writel((void *)(regs + USB_HOST_CTRL_REG_OFFSE),
			    val | ULPI_BYPASS_EN);
	}
}

/* PHY_TUNE */
#define USBPHYTUNE					(0x818)
#define USBPHYTUNE_COMPDISTUNE_MASK			GENMASK(25, 23)
#define USBPHYTUNE_COMPDISTUNE_SHIFT			23
#define USBPHYTUNE_TXVREFTUNE_MASK			GENMASK(11, 8)
#define USBPHYTUNE_TXVREFTUNE_SHIFT			8
#define USBPHYTUNE_TXVREFTUNE(_x) \
	(((_x) << USBPHYTUNE_TXVREFTUNE_SHIFT) & USBPHYTUNE_TXVREFTUNE_MASK)
#define USBPHYTUNE_TXPREEMPAMPTUNE_MASK			GENMASK(1, 0)
#define USBPHYTUNE_TXPREEMPAMPTUNE_SHIFT		0
#define USBPHYTUNE_TXPREEMPAMPTUNE(_x) \
	(((_x) << USBPHYTUNE_TXPREEMPAMPTUNE_SHIFT) & \
	 USBPHYTUNE_TXPREEMPAMPTUNE_MASK)
#define USBPHYTUNE_TXPREEMPAMPTUNE_DISABLE		0x0	/* Pre-emphasis disabled, 600 uA */
#define USBPHYTUNE_TXPREEMPAMPTUNE_1X			0x1	/* 1X pre-emphasis current */
#define USBPHYTUNE_TXPREEMPAMPTUNE_2X			0x2	/* 2X pre-emphasis current */
#define USBPHYTUNE_TXPREEMPAMPTUNE_3X			0x3	/* 3X pre-emphasis current */

/* Host PLL status */
#define USB_HOST_PLL_COM				0x878
#define USB_HOST_PLL_LOCKED				BIT(23)
#define USB_HOST_PLL_LOCK_TIMEOUT			20

static bool aic_ehci_phy_has_pll(struct generic_ehci *priv)
{
	int i;

	if (!priv->phy_count)
		return false;

	for (i = 0; i < priv->phy_count; i++) {
		if (ofnode_device_is_compatible(dev_ofnode(priv->phys[i].dev),
						"artinchip,aic-usb-phy-v2.0"))
			return true;
	}

	return false;
}

static int aic_ehci_wait_pll_locked(struct udevice *dev,
				    struct generic_ehci *priv,
				    struct ehci_hccr *hccr)
{
	unsigned long regs = (unsigned long)hccr;
	int i;

	if (!aic_ehci_phy_has_pll(priv))
		return 0;

	for (i = 0; i < USB_HOST_PLL_LOCK_TIMEOUT; i++) {
		if (readl((void *)(regs + USB_HOST_PLL_COM)) &
		    USB_HOST_PLL_LOCKED)
			return 0;
		udelay(100);
	}

	dev_err(dev, "USB host PLL lock timeout\n");
	return -ETIMEDOUT;
}

static void aic_ehci_set_phy_param(struct generic_ehci *priv, struct ehci_hccr *hccr)
{
	unsigned long regs = (unsigned long)hccr;
	u32 phytune = 0;

	phytune = readl((void *)(regs + USBPHYTUNE));

	if (priv->txpreempamptune) {
		phytune &= ~USBPHYTUNE_TXPREEMPAMPTUNE_MASK;
		phytune |= USBPHYTUNE_TXPREEMPAMPTUNE(
			priv->txpreempamptune);
	}
	if (priv->txvreftune) {
		phytune &= ~USBPHYTUNE_TXVREFTUNE_MASK;
		phytune |= USBPHYTUNE_TXVREFTUNE(priv->txvreftune);
	}

	writel(phytune, (void *)(regs + USBPHYTUNE));
	printf("EHCI set tx tuning: vref=0x%02x preemp=0x%x, phytune: 0x%08x\n",
		priv->txvreftune, priv->txpreempamptune, readl((void *)(regs + USBPHYTUNE)));
}

static int aic_ehci_setup_phys(struct udevice *dev)
{
	struct generic_ehci *priv = dev_get_priv(dev);
	int count, i, ret;

	priv->phy_count = 0;
	priv->phy_init_count = 0;
	count = dev_count_phandle_with_args(dev, "phys", "#phy-cells", 0);
	if (count <= 0)
		return 0;	/* legacy dts (luban-1.0) has no "phys" */

	if (count > AIC_USB_PHY_MAX) {
		dev_err(dev, "too many phy, %d\n", count);
		return -EINVAL;
	}

	for (i = 0; i < count; i++) {
		ret = generic_phy_get_by_index(dev, i, &priv->phys[i]);
		if (ret) {
			if (ret == -ENOENT)
				break;
			dev_err(dev, "failed to get usb phy %d, ret=%d\n", i,
				ret);
			return ret;
		}
		priv->phy_count++;
	}

	return 0;
}

/*
 * New dts design: the ohci node is embedded in usbh and the PHY
 * clock/reset are managed by the phy driver (artinchip,aic-usb-phy).
 * To align with the kernel change 9f6e1efae8 ("usb:phy: setup clk/reset
 * based on phy framework"), the PHY has to be initialized before this
 * controller's reset is deasserted: clk -> phy -> reset.  For legacy
 * dts without "phys" the original clk -> reset order is kept.
 */
static int aic_ehci_phy_init(struct udevice *dev)
{
	struct generic_ehci *priv = dev_get_priv(dev);
	int i, ret;

	/*
	 * usbh1 may reference two PHYs: "usb2-phy" (index 0) and
	 * "ext-phy" (index 1).  Initialize from high index to low so that
	 * ext-phy goes first, same as the kernel driver (phy_init(ext_phy)
	 * before phy_init(usb2_phy) in aic_ehci_platform_power_on).
	 */
	for (i = priv->phy_count - 1; i >= 0; i--) {
		/* wait USB-PHY work stable */
		ret = generic_phy_init(&priv->phys[i]);
		if (ret) {
			dev_err(dev, "failed to init usb phy %d\n", i);
			goto err_exit_phys;
		}
		mdelay(1);
		priv->phy_init_count++;
	}

	return 0;

err_exit_phys:
	for (i = i + 1; i < priv->phy_count; i++)
		generic_phy_exit(&priv->phys[i]);
	priv->phy_init_count = 0;

	return ret;
}

/*
 * Only release the PHYs that this controller has initialized itself.
 * A PHY may be shared with other consumers: the phy driver keeps a use
 * count per PHY, so calling exit on a PHY that we never initialized
 * would drop the count of another consumer and shut the PHY down while
 * it is still in use.
 */
static int aic_ehci_phy_power_on(struct udevice *dev)
{
	struct generic_ehci *priv = dev_get_priv(dev);
	int i, ret;

	for (i = priv->phy_init_count - 1; i >= 0; i--) {
		ret = generic_phy_power_on(&priv->phys[i]);
		if (ret) {
			dev_err(dev, "failed to power on usb phy %d\n", i);
			return ret;
		}
	}

	return 0;
}

static void aic_ehci_phy_shutdown(struct udevice *dev)
{
	struct generic_ehci *priv = dev_get_priv(dev);
	int i;

	for (i = priv->phy_init_count - 1; i >= 0; i--)
		generic_phy_power_off(&priv->phys[i]);

	for (i = 0; i < priv->phy_init_count; i++)
		generic_phy_exit(&priv->phys[i]);

	priv->phy_init_count = 0;
}

static int aic_ehci_clk_enable(struct generic_ehci *priv)
{
	int i, err;

	for (i = 0; i < priv->clock_count; i++) {
		err = clk_enable(&priv->clocks[i]);
		if (err && err != -ENOSYS)
			return err;
	}

	return 0;
}

/*
 * New dts design: the ohci node is embedded into usbh, so the ohci
 * device is created by the ehci driver instead of being bound by DM.
 * U-Boot's USB uclass treats the DT children of a host controller as
 * pre-bound devices on the root hub, which breaks a second controller
 * bound as child, so the ohci driver refuses to be auto-bound under
 * usbh (see ohci-aic.c) and we bind it to usbh's DM parent here.
 * When the ohci driver is not built in (-ENOENT), just skip it.
 * Failures never fail this controller: USB 2.0 still works without the
 * companion, so only warnings are printed.
 */
static void aic_ehci_create_ohci_dev(struct udevice *dev)
{
	struct generic_ehci *priv = dev_get_priv(dev);
	struct udevice *ohci_dev;
	ofnode node, child;
	int ret;

	priv->ohci_dev = NULL;
	node = dev_ofnode(dev);
	ofnode_for_each_subnode(child, node) {
		if (!ofnode_is_enabled(child))
			continue;
		if (ofnode_device_is_compatible(child,
						"artinchip,aic-ohci-v1.0"))
			break;
	}
	if (!ofnode_valid(child))
		return;		/* legacy dts: ohci is bound by DM alone */

	/* Reuse the device left by a previous usb start/stop cycle */
	ret = uclass_find_device_by_ofnode(UCLASS_USB, child, &ohci_dev);
	if (ret) {
		ret = device_bind_driver_to_node(dev->parent, "ohci_generic",
						 ofnode_get_name(child),
						 child, &ohci_dev);
		if (ret) {
			if (ret == -ENOENT)
				dev_dbg(dev, "ohci driver is not built in\n");
			else
				dev_warn(dev, "failed to bind ohci: %d\n", ret);
			return;
		}
	}

	ret = device_probe(ohci_dev);
	if (ret) {
		dev_warn(dev, "failed to probe %s: %d\n",
			 ofnode_get_name(child), ret);
		device_unbind(ohci_dev);
		return;
	}

	priv->ohci_dev = ohci_dev;
	dev_info(dev, "created OHCI companion device %s\n",
		 ofnode_get_name(child));
}

static int ehci_usb_probe(struct udevice *dev)
{
	struct generic_ehci *priv = dev_get_priv(dev);
	struct ehci_hccr *hccr;
	struct ehci_hcor *hcor;
	int i, err, ret, clock_nb, reset_nb;

	err = 0;
	priv->clock_count = 0;
	clock_nb = ofnode_count_phandle_with_args(dev_ofnode(dev), "clocks",
						  "#clock-cells", 0);
	if (clock_nb > 0) {
		priv->clocks = devm_kcalloc(dev, clock_nb, sizeof(struct clk),
					    GFP_KERNEL);
		if (!priv->clocks)
			return -ENOMEM;

		for (i = 0; i < clock_nb; i++) {
			err = clk_get_by_index(dev, i, &priv->clocks[i]);

			if (err < 0)
				break;
			priv->clock_count++;
		}
	} else {
		if (clock_nb != -ENOENT) {
			dev_err(dev, "failed to get clock phandle(%d)\n",
				clock_nb);
			return clock_nb;
		}
	}

	/* Get resets first, but do not deassert until the PHY is ready */
	priv->reset_count = 0;
	reset_nb = ofnode_count_phandle_with_args(dev_ofnode(dev), "resets",
						  "#reset-cells", 0);
	if (reset_nb > 0) {
		priv->resets = devm_kcalloc(dev, reset_nb,
					    sizeof(struct reset_ctl),
					    GFP_KERNEL);
		if (!priv->resets)
			return -ENOMEM;

		for (i = 0; i < reset_nb; i++) {
			err = reset_get_by_index(dev, i, &priv->resets[i]);
			if (err < 0)
				break;
			priv->reset_count++;
		}
	} else {
		if (reset_nb != -ENOENT) {
			dev_err(dev, "failed to get reset phandle(%d)\n",
				reset_nb);
			goto clk_err;
		}
	}

	priv->txpreempamptune = dev_read_u32_default(dev, "aic,txpreempamptune", 0);
	if (priv->txpreempamptune)
		dev_info(dev, "txpreempamptune = 0x%x\n", priv->txpreempamptune);

	priv->txvreftune = dev_read_u32_default(dev, "aic,txvreftune", 0);
	if (priv->txvreftune)
		dev_info(dev, "txvreftune = 0x%x\n", priv->txvreftune);

	err = aic_ehci_setup_phys(dev);
	if (err)
		goto clk_err;

	if (priv->phy_count) {
		err = aic_ehci_phy_init(dev);
		if (err)
			goto reset_err;

		err = aic_ehci_clk_enable(priv);
		if (err)
			goto phy_err;

		err = aic_ehci_phy_power_on(dev);
		if (err)
			goto phy_err;
	} else {
		/* Legacy DTS without "phys": keep the original order */
		err = aic_ehci_clk_enable(priv);
		if (err)
			goto clk_err;
	}

	/* Deassert the controller resets after the PHY is up */
	for (i = 0; i < priv->reset_count; i++) {
		err = reset_deassert(&priv->resets[i]);
		if (err) {
			dev_err(dev, "failed to deassert reset %d\n", i);
			reset_free(&priv->resets[i]);
			goto phy_err;
		}
	}

	err = ehci_enable_vbus_supply(dev);
	if (err)
		goto phy_err;

	hccr = map_physmem(dev_read_addr(dev), 0x1000, MAP_NOCACHE);
	hcor = (struct ehci_hcor *)((uintptr_t)hccr +
				    HC_LENGTH(ehci_readl(&hccr->cr_capbase)));

	err = aic_ehci_wait_pll_locked(dev, priv, hccr);
	if (err)
		goto phy_err;

	aic_ehci_set_phy_type(hccr, PHY_TYPE_UTMI);

	aic_ehci_set_phy_param(priv, hccr);

	err = ehci_register(dev, hccr, hcor, NULL, 0, USB_INIT_HOST);
	if (err)
		goto phy_err;

	aic_ehci_create_ohci_dev(dev);

	return 0;

phy_err:
	aic_ehci_phy_shutdown(dev);

	ret = ehci_disable_vbus_supply(priv);
	if (ret)
		dev_err(dev, "failed to disable VBUS supply\n");

reset_err:
	ret = reset_release_all(priv->resets, priv->reset_count);
	if (ret)
		dev_err(dev, "failed to assert all resets\n");
clk_err:
	ret = clk_release_all(priv->clocks, priv->clock_count);
	if (ret)
		dev_err(dev, "failed to disable all clocks\n");

	return err;
}

static int ehci_usb_remove(struct udevice *dev)
{
	struct generic_ehci *priv = dev_get_priv(dev);
	int ret;

	/* Stop the OHCI companion first, while the shared PHY is alive */
	if (priv->ohci_dev) {
		ret = device_remove(priv->ohci_dev, DM_REMOVE_NORMAL);
		if (ret)
			dev_warn(dev, "failed to remove %s: %d\n",
				 priv->ohci_dev->name, ret);
		priv->ohci_dev = NULL;
	}

	ret = ehci_deregister(dev);
	if (ret)
		return ret;

	aic_ehci_phy_shutdown(dev);

	ret = ehci_disable_vbus_supply(priv);
	if (ret)
		return ret;

	ret =  reset_release_all(priv->resets, priv->reset_count);
	if (ret)
		return ret;

	return clk_release_all(priv->clocks, priv->clock_count);
}

static const struct udevice_id ehci_usb_ids[] = {
	{ .compatible = "artinchip,aic-usbh-v1.0" },
	{ }
};

U_BOOT_DRIVER(ehci_generic) = {
	.name	= "ehci_generic",
	.id	= UCLASS_USB,
	.of_match = ehci_usb_ids,
	.probe = ehci_usb_probe,
	.remove = ehci_usb_remove,
	.ops	= &ehci_usb_ops,
	.priv_auto	= sizeof(struct generic_ehci),
	.flags	= DM_FLAG_ALLOC_PRIV_DMA,
};
