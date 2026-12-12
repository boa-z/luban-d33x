// SPDX-License-Identifier: GPL-2.0-only
/*
 * AHBCFG driver of ArtInChip SoC
 *
 * Copyright (C) 2025 ArtInChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 */
#include <linux/platform_device.h>
#include <linux/err.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_net.h>

#define DEV_NAME		"ahbcfg"

#define AHBCFG_SDMC0_REG	0x0
#define AHBCFG_SDMC1_REG	0x10
#define AHBCFG_USBH0_REG	0x30
#define AHBCFG_USBH1_REG	0x40

struct ahbcfg_dev {
	void __iomem *regs;
	struct device *dev;
};

static void ahbcfg_init(struct ahbcfg_dev *ahbcfg)
{
#ifdef CONFIG_USB_EHCI_HCD_AIC
	u32 val = 0xF010000;

	if (unlikely(!ahbcfg))
		return;

	writel(val, ahbcfg->regs + AHBCFG_USBH0_REG);
	writel(val, ahbcfg->regs + AHBCFG_USBH1_REG);
#endif
}

#ifdef CONFIG_PM
static int ahbcfg_pm_suspend(struct device *dev)
{
	return 0;
}

static int aic_ahbcfg_pm_resume(struct device *dev)
{
	struct ahbcfg_dev *ahbcfg = dev_get_drvdata(dev);

	ahbcfg_init(ahbcfg);
	return 0;
}

static const struct dev_pm_ops ahbcfg_pm_ops = {
	SET_SYSTEM_SLEEP_PM_OPS(ahbcfg_pm_suspend, aic_ahbcfg_pm_resume)
};

#define AHBCFG_PM_OPS	(&ahbcfg_pm_ops)
#else
#define AHBCFG_PM_OPS	NULL
#endif

static int ahbcfg_probe(struct platform_device *pdev)
{
	struct ahbcfg_dev *ahbcfg = NULL;

	ahbcfg = devm_kzalloc(&pdev->dev,
				sizeof(struct ahbcfg_dev), GFP_KERNEL);
	if (!ahbcfg)
		return -ENOMEM;
	ahbcfg->dev = &pdev->dev;

	ahbcfg->regs = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(ahbcfg->regs))
		return PTR_ERR(ahbcfg->regs);

	ahbcfg_init(ahbcfg);
	dev_info(&pdev->dev, "ArtInChip AHBCFG Loaded\n");
	return 0;
}

static int ahbcfg_remove(struct platform_device *pdev)
{
	return 0;
}

static const struct of_device_id aic_ahbcfg_dt_ids[] = {
	{.compatible = "artinchip,aic-ahbcfg-v1.0"},
	{}
};
MODULE_DEVICE_TABLE(of, aic_ahbcfg_dt_ids);

static struct platform_driver ahbcfg_driver = {
	.probe	= ahbcfg_probe,
	.remove	= ahbcfg_remove,
	.driver	= {
		.name		= DEV_NAME,
		.of_match_table	= of_match_ptr(aic_ahbcfg_dt_ids),
		.pm		= AHBCFG_PM_OPS,
	},
};

module_platform_driver(ahbcfg_driver);

MODULE_AUTHOR("Matteo <duanmt@artinchip.com>");
MODULE_DESCRIPTION("AHBCFG driver of ArtInChip SoC");
MODULE_LICENSE("GPL");
MODULE_ALIAS("platform:ahbcfg");
