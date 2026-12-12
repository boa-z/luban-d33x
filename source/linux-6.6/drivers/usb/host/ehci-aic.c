// SPDX-License-Identifier: GPL-2.0
/*
 * Artinchip EHCI driver
 *
 * Copyright (C) 2020-2026 ArtInChip – All Rights Reserved
 *
 * Author: Matteo <duanmt@artinchip.com>
 *
 */

#include <linux/clk.h>
#include <linux/dma-mapping.h>
#include <linux/err.h>
#include <linux/kernel.h>
#include <linux/hrtimer.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/of_irq.h>
#include <linux/phy/phy.h>
#include <linux/platform_device.h>
#include <linux/reset.h>
#include <linux/usb.h>
#include <linux/usb/hcd.h>
#include <linux/usb/ehci_pdriver.h>
#include <linux/pinctrl/consumer.h>
#include <linux/gpio.h>
#include <linux/of_gpio.h>

#include "ehci.h"

#define USB_RES_CAL_EN_SHIFT	8
#define USB_RES_CAL_EN_MASK	BIT(8)
#define USB_RES_CAL_VAL_SHIFT	0
#define USB_RES_CAL_VAL_MASK	GENMASK(7, 0)
#define USB_RES_CAL_VAL_DEF	0x40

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
#define USBPHYTUNE_TXPREEMPAMPTUNE(_x)			((_x) << USBPHYTUNE_TXPREEMPAMPTUNE_SHIFT)
#define USBPHYTUNE_TXPREEMPAMPTUNE_DISABLE		0x0	/* Pre-emphasis disabled, 600 uA */
#define USBPHYTUNE_TXPREEMPAMPTUNE_1X			0x1	/* 1X pre-emphasis current */
#define USBPHYTUNE_TXPREEMPAMPTUNE_2X			0x2	/* 2X pre-emphasis current */
#define USBPHYTUNE_TXPREEMPAMPTUNE_3X			0x3	/* 3X pre-emphasis current */
struct aic_usb_res_cfg {
	void __iomem *addr;
	u32 resis;
};

struct aic_ehci_platform_priv {
	struct aic_usb_res_cfg usb_res_cfg;
	struct clk *clk;
	struct clk *clk48;
	struct reset_control *rst;
	struct phy *phy;
	struct phy *ext_phy;
	struct platform_device *pdev_ohci;
	void __iomem *regs_aic;
	u32 txvreftune;
	u32 txpreempamptune;
	bool enable;
};

#define DRIVER_DESC "Artinchip EHCI driver"

#define hcd_to_ehci_priv(h) \
	((struct aic_ehci_platform_priv *)hcd_to_ehci(h)->priv)

static const char hcd_name[] = "ehci-aic";

#define EHCI_CAPS_SIZE 0x10
#define AHB2STBUS_INSREG01 (EHCI_CAPS_SIZE + 0x84)

#define USB_HOST_CTRL_REG_OFFSE 0x800
#define ULPI_BYPASS_EN 0x1
#define PHY_TYPE_ULPI 0
#define PHY_TYPE_UTMI 1

static void aic_ehci_set_phy_type(struct usb_hcd *hcd, int phy_type)
{
	struct aic_ehci_platform_priv *priv = hcd_to_ehci_priv(hcd);
	u32 val;

	if (!priv->regs_aic)
		return;

	val = readl(priv->regs_aic);

	if (phy_type == PHY_TYPE_ULPI)
		writel(val & ~ULPI_BYPASS_EN, priv->regs_aic);
	else
		writel(val | ULPI_BYPASS_EN, priv->regs_aic);
}

static void aic_ehci_set_phy_param(struct usb_hcd *hcd)
{
	struct aic_ehci_platform_priv *priv = hcd_to_ehci_priv(hcd);
	unsigned long regs = (unsigned long)hcd->regs;
	u32 phytune;

	phytune = readl((void *)regs + USBPHYTUNE);

	if (priv->txvreftune) {
		phytune &= ~USBPHYTUNE_TXVREFTUNE_MASK;
		phytune |= USBPHYTUNE_TXVREFTUNE(priv->txvreftune);
	}
	if (priv->txpreempamptune) {
		phytune &= ~USBPHYTUNE_TXPREEMPAMPTUNE_MASK;
		phytune |= USBPHYTUNE_TXPREEMPAMPTUNE(priv->txpreempamptune);
	}
	writel(phytune, (void *)regs + USBPHYTUNE);
	pr_info("EHCI set tx tuning: vref=%u preemp=%u, phytune: 0x%08x\n",
		priv->txvreftune, priv->txpreempamptune, readl((void *)regs + USBPHYTUNE));
}

static void aic_ehci_set_usb_res(void __iomem *ctl_reg, u32 resis)
{
	u32 val;

	if (ctl_reg == NULL)
		return;

	resis &= USB_RES_CAL_VAL_MASK;
	val = readl(ctl_reg);
	val &= ~USB_RES_CAL_VAL_MASK;
	val |= resis << USB_RES_CAL_VAL_SHIFT;
	val |= 1 << USB_RES_CAL_EN_SHIFT;
	writel(val, ctl_reg);
}

static int aic_ehci_get_res_cfg(struct device_node *np, struct aic_usb_res_cfg *cfg,
				const char *property)
{
	int len, index, offset, res;
	const __be32 *prop;
	struct device_node *child_np;

	prop = of_get_property(np, property, &len);
	if (!prop || len < 4 * sizeof(__be32))
		return -ENODEV;

	child_np = of_find_node_by_phandle(be32_to_cpup(prop++));
	if (!child_np)
		return -ENODEV;

	index = be32_to_cpup(prop++);
	offset = be32_to_cpup(prop++);
	res = be32_to_cpup(prop);
	cfg->addr = of_iomap(child_np, index);
	if (!cfg->addr) {
		of_node_put(child_np);
		return -ENOMEM;
	}

	cfg->addr += offset;
	cfg->resis = res;
	pr_debug("property : %s \n", property);
	pr_debug("child_np : %s \n", child_np->name);
	pr_debug("offset : %#x  res : %#x \n", offset, res);

	of_node_put(child_np);
	return 0;
}

static int aic_ehci_platform_reset(struct usb_hcd *hcd)
{
	struct platform_device *pdev = to_platform_device(hcd->self.controller);
	struct usb_ehci_pdata *pdata = dev_get_platdata(&pdev->dev);
	struct aic_ehci_platform_priv *priv = hcd_to_ehci_priv(hcd);
	struct ehci_hcd *ehci = hcd_to_ehci(hcd);
	u32 threshold;

	aic_ehci_set_usb_res(priv->usb_res_cfg.addr, priv->usb_res_cfg.resis);

	aic_ehci_set_phy_param(hcd);

	/* Set EHCI packet buffer IN/OUT threshold (in DWORDs) */
#ifdef CONFIG_USB_EHCI_HCD_AIC
	/* Must increase the OUT threshold to avoid underrun. (FIFO size - 4) */
	threshold = 32 | (127 << 16);
#else
	/* According the databook. (FIFO size / 4) */
	threshold = 32 | (32 << 16);
#endif
	writel(threshold, hcd->regs + AHB2STBUS_INSREG01);

	ehci->caps = hcd->regs + pdata->caps_offset;
	return ehci_setup(hcd);
}

static int aic_ehci_platform_power_on(struct platform_device *dev)
{
	struct usb_hcd *hcd = platform_get_drvdata(dev);
	struct aic_ehci_platform_priv *priv = hcd_to_ehci_priv(hcd);
	int ret;

	if (priv->enable)
		return 0;

	/* some SoCs don't have a dedicated 48Mhz clock, but those that do
	 * need the rate to be explicitly set
	 */
	ret = clk_set_rate(priv->clk48, 48000000);
	if (ret)
		return ret;

	ret = clk_prepare_enable(priv->clk);
	if (ret)
		return ret;

	usleep_range(100, 200);
	ret = phy_init(priv->ext_phy);
	if (ret)
		goto err_disable_clks;

	usleep_range(100, 200);
	ret = phy_init(priv->phy);
	if (ret)
		goto err_exit_ext_phy;

	usleep_range(100, 200);
	ret = phy_power_on(priv->ext_phy);
	if (ret)
		goto err_exit_phy;

	ret = phy_power_on(priv->phy);
	if (ret)
		goto err_power_off_ext;

	usleep_range(100, 200);
	ret = reset_control_deassert(priv->rst);
	if (ret)
		goto err_power_off_phy;

	priv->enable = true;
	return 0;

err_power_off_phy:
	phy_power_off(priv->phy);
err_power_off_ext:
	phy_power_off(priv->ext_phy);
err_exit_phy:
	phy_exit(priv->phy);
err_exit_ext_phy:
	phy_exit(priv->ext_phy);
err_disable_clks:
	clk_disable_unprepare(priv->clk);

	return ret;
}

static void aic_ehci_platform_power_off(struct platform_device *dev)
{
	struct usb_hcd *hcd = platform_get_drvdata(dev);
	struct aic_ehci_platform_priv *priv = hcd_to_ehci_priv(hcd);

	if (!priv->enable)
		return;

	reset_control_assert(priv->rst);

	phy_power_off(priv->phy);
	phy_power_off(priv->ext_phy);

	phy_exit(priv->phy);
	phy_exit(priv->ext_phy);

	clk_disable_unprepare(priv->clk);

	priv->enable = false;
}

static struct hc_driver __read_mostly ehci_platform_hc_driver;

static const struct ehci_driver_overrides platform_overrides __initconst = {
	.reset =		aic_ehci_platform_reset,
	.extra_priv_size =	sizeof(struct aic_ehci_platform_priv),
};

static struct usb_ehci_pdata ehci_platform_defaults = {
	.power_on      = aic_ehci_platform_power_on,
	.power_suspend = aic_ehci_platform_power_off,
	.power_off     = aic_ehci_platform_power_off,
};

static int aic_ehci_create_ohci_dev(struct platform_device *dev, struct device_node *ohci_np)
{
	struct aic_ehci_platform_priv *priv;
	struct platform_device *pdev_ohci;
	struct resource ohci_res[2];
	struct usb_hcd *hcd;
	int ohci_irq;
	int err;

	hcd = platform_get_drvdata(dev);
	priv = hcd_to_ehci_priv(hcd);

	pdev_ohci = platform_device_alloc("aic-ohci", PLATFORM_DEVID_AUTO);
	if (!pdev_ohci)
		return -ENOMEM;

	pdev_ohci->dev.parent = &dev->dev;
	pdev_ohci->dev.of_node = of_node_get(ohci_np);

	/* Read OHCI resources from the DT child node */
	memset(ohci_res, 0, sizeof(ohci_res));
	if (of_address_to_resource(ohci_np, 0, &ohci_res[0])) {
		dev_err(&dev->dev, "failed to parse OHCI reg from DT\n");
		err = -EINVAL;
		goto err_put_ohci_dev;
	}
	ohci_irq = of_irq_get(ohci_np, 0);
	if (ohci_irq <= 0) {
		dev_err(&dev->dev, "failed to parse OHCI IRQ from DT\n");
		err = ohci_irq ? : -ENODATA;
		goto err_put_ohci_dev;
	}

	ohci_res[0].flags = IORESOURCE_MEM;
	ohci_res[1].start = ohci_irq;
	ohci_res[1].end   = ohci_irq;
	ohci_res[1].flags = IORESOURCE_IRQ;

	err = platform_device_add_resources(pdev_ohci, ohci_res, 2);
	if (err)
		goto err_put_ohci_dev;

	err = platform_device_add(pdev_ohci);
	if (err)
		goto err_put_ohci_dev;

	priv->pdev_ohci = pdev_ohci;
	dev_info(&dev->dev, "OHCI companion device created%s\n",
		 ohci_np ? " (from DT)" : "");

	return 0;

err_put_ohci_dev:
	of_node_put(ohci_np);
	platform_device_put(pdev_ohci);
	return err;
}

static int aic_ehci_platform_probe(struct platform_device *dev)
{
	struct usb_ehci_pdata *pdata = &ehci_platform_defaults;
	struct aic_ehci_platform_priv *priv;
	struct device_node *ohci_np = NULL;
	struct resource *res_mem;
	struct usb_hcd *hcd;
	int err, irq;

	if (usb_disabled())
		return -ENODEV;

	ohci_np = of_get_compatible_child(dev->dev.of_node,
					  "artinchip,aic-ohci-v1.0");
	if (!ohci_np)
		return -ENODEV;

	irq = platform_get_irq(dev, 0);
	if (irq < 0) {
		err = irq;
		goto err_put_ohci_np;
	}
	res_mem = platform_get_resource(dev, IORESOURCE_MEM, 0);
	if (!res_mem) {
		dev_err(&dev->dev, "no memory resource provided");
		err = -ENXIO;
		goto err_put_ohci_np;
	}

	hcd = usb_create_hcd(&ehci_platform_hc_driver, &dev->dev,
			     dev_name(&dev->dev));
	if (!hcd) {
		err = -ENOMEM;
		goto err_put_ohci_np;
	}

	platform_set_drvdata(dev, hcd);
	dev->dev.platform_data = pdata;
	priv = hcd_to_ehci_priv(hcd);

	priv->ext_phy = devm_phy_optional_get(&dev->dev, "ext-phy");
	if (IS_ERR(priv->ext_phy)) {
		dev_warn(&dev->dev, "ext-phy not found\n");
		priv->ext_phy = NULL;
	}

	priv->phy = devm_phy_optional_get(&dev->dev, "usb2-phy");
	if (IS_ERR(priv->phy)) {
		err = PTR_ERR(priv->phy);
		dev_warn(&dev->dev, "phy not found\n");
		priv->phy = NULL;
		goto err_put_hcd;
	}

	aic_ehci_get_res_cfg(dev->dev.of_node, &priv->usb_res_cfg, "aic,usbh-ext-resistance");

	err = of_property_read_u32(dev->dev.of_node, "aic,txvreftune",
				   &priv->txvreftune);
	if (err) {
		dev_info(&dev->dev, "txvreftune not configured, use default\n");
		priv->txvreftune = 0;
	} else {
		dev_info(&dev->dev, "txvreftune = %u\n", priv->txvreftune);
	}

	err = of_property_read_u32(dev->dev.of_node, "aic,txpreempamptune",
				   &priv->txpreempamptune);
	if (err) {
		dev_info(&dev->dev, "txpreempamptune not configured, use default\n");
		priv->txpreempamptune = 0;
	} else {
		dev_info(&dev->dev, "txpreempamptune = %u\n", priv->txpreempamptune);
	}

	priv->clk = devm_clk_get(&dev->dev, "usbh");
	if (IS_ERR(priv->clk)) {
		err = PTR_ERR(priv->clk);
		dev_warn(&dev->dev, "clk not found: %d\n", err);
		priv->clk = NULL;
		goto err_put_hcd;
	}

	/* some SoCs don't have a dedicated 48Mhz clock, but those that
	 * do need the rate to be explicitly set
	 */
	priv->clk48 = devm_clk_get(&dev->dev, "clk48");
	if (IS_ERR(priv->clk48)) {
		dev_info(&dev->dev, "48MHz clk not found\n");
		priv->clk48 = NULL;
	}

	priv->rst = devm_reset_control_get_optional_shared(&dev->dev, "usbh");
	if (IS_ERR(priv->rst)) {
		err = PTR_ERR(priv->rst);
		dev_warn(&dev->dev, "rst not found: %d\n", err);
		priv->rst = NULL;
		goto err_put_hcd;
	}

	if (pdata->power_on) {
		err = pdata->power_on(dev);
		if (err < 0)
			goto err_put_hcd;
	}

	hcd->rsrc_start = res_mem->start;
	hcd->rsrc_len = resource_size(res_mem);

	hcd->regs = devm_ioremap_resource(&dev->dev, res_mem);
	if (IS_ERR(hcd->regs)) {
		err = PTR_ERR(hcd->regs);
		goto err_power_off;
	}

	/* Map the specific register of aic from second reg entry */
	priv->regs_aic = devm_platform_ioremap_resource(dev, 1);
	if (IS_ERR(priv->regs_aic)) {
		err = PTR_ERR(priv->regs_aic);
		dev_err(&dev->dev, "failed to map the specific register of aic, err: %d\n", err);
		goto err_power_off;
	}

	aic_ehci_set_phy_type(hcd, PHY_TYPE_UTMI);

	err = usb_add_hcd(hcd, irq, IRQF_SHARED);
	if (err)
		goto err_power_off;

	device_wakeup_enable(hcd->self.controller);
	platform_set_drvdata(dev, hcd);

	/* Create OHCI companion device */
	err = aic_ehci_create_ohci_dev(dev, ohci_np);
	if (err)
		goto err_remove_hcd;

	of_node_put(ohci_np);
	return 0;

err_remove_hcd:
	usb_remove_hcd(hcd);
err_power_off:
	if (pdata->power_off)
		pdata->power_off(dev);
err_put_hcd:
	if (pdata == &ehci_platform_defaults)
		dev->dev.platform_data = NULL;

	usb_put_hcd(hcd);
err_put_ohci_np:
	of_node_put(ohci_np);
	return err;
}

static void aic_ehci_platform_remove(struct platform_device *dev)
{
	struct usb_hcd *hcd = platform_get_drvdata(dev);
	struct usb_ehci_pdata *pdata = dev_get_platdata(&dev->dev);
	struct aic_ehci_platform_priv *priv = hcd_to_ehci_priv(hcd);

	/* Remove OHCI companion device first */
	if (priv->pdev_ohci) {
		of_node_put(priv->pdev_ohci->dev.of_node);
		platform_device_unregister(priv->pdev_ohci);
	}

	usb_remove_hcd(hcd);

	if (pdata->power_off)
		pdata->power_off(dev);

	usb_put_hcd(hcd);

	if (pdata == &ehci_platform_defaults)
		dev->dev.platform_data = NULL;
}

#ifdef CONFIG_PM_SLEEP

static int aic_ehci_suspend(struct device *dev)
{
	struct usb_hcd *hcd = dev_get_drvdata(dev);
	struct usb_ehci_pdata *pdata = dev_get_platdata(dev);
	struct platform_device *pdev = to_platform_device(dev);
	bool do_wakeup = device_may_wakeup(dev);
	int ret;

	ret = ehci_suspend(hcd, do_wakeup);
	if (ret)
		return ret;

	if (pdata->power_suspend)
		pdata->power_suspend(pdev);

	pinctrl_pm_select_sleep_state(dev);

	return ret;
}

static int aic_ehci_resume(struct device *dev)
{
	struct usb_hcd *hcd = dev_get_drvdata(dev);
	struct usb_ehci_pdata *pdata = dev_get_platdata(dev);
	struct platform_device *pdev = to_platform_device(dev);
	int err;

	pinctrl_pm_select_default_state(dev);

	if (pdata->power_on) {
		err = pdata->power_on(pdev);
		if (err < 0)
			return err;
	}

	ehci_resume(hcd, false);
	return 0;
}

static SIMPLE_DEV_PM_OPS(aic_ehci_pm_ops, aic_ehci_suspend, aic_ehci_resume);

#endif /* CONFIG_PM_SLEEP */

static const struct of_device_id aic_ehci_ids[] = {
	{ .compatible = "artinchip,aic-usbh-v1.0", },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, aic_ehci_ids);

static struct platform_driver ehci_platform_driver = {
	.probe		= aic_ehci_platform_probe,
	.remove_new	= aic_ehci_platform_remove,
	.shutdown	= usb_hcd_platform_shutdown,
	.driver		= {
	.name		= "aic-ehci",
#ifdef CONFIG_PM_SLEEP
	.pm		= &aic_ehci_pm_ops,
#endif
	.of_match_table = aic_ehci_ids,
	}
};

static int __init ehci_platform_init(void)
{
	if (usb_disabled())
		return -ENODEV;

	pr_info("%s: " DRIVER_DESC "\n", hcd_name);

	ehci_init_driver(&ehci_platform_hc_driver, &platform_overrides);
	return platform_driver_register(&ehci_platform_driver);
}
module_init(ehci_platform_init);

static void __exit ehci_platform_cleanup(void)
{
	platform_driver_unregister(&ehci_platform_driver);
}
module_exit(ehci_platform_cleanup);

MODULE_DESCRIPTION(DRIVER_DESC);
MODULE_AUTHOR(" Matteo <duanmt@artinchip.com>");
MODULE_LICENSE("GPL");
