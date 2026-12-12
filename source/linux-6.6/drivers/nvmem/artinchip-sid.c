// SPDX-License-Identifier: GPL-2.0+
/*
 * Copyright (c) 2022-2025, ArtInChip Technology Co., Ltd
 */

#include <linux/device.h>
#include <linux/io.h>
#include <linux/kernel.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/nvmem-provider.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/platform_device.h>
#include <linux/clk.h>
#include <linux/reset.h>

#define SID_REG_CTL		(0x0000)
#define SID_REG_ADDR	(0x0004)
#define SID_REG_WDATA	(0x0008)
#define SID_REG_RDATA	(0x000C)
#define SID_REG_VERSION	(0x00FC)
#define SID_REG_SRAM	(0x200)

#define SID_STATUS_OFS	(8)
#define SID_STATUS_MSK	(0x1F << SID_STATUS_OFS)

struct aic_sid {
	void __iomem *base;
	struct platform_device *pdev;
	struct clk *clk;
	struct reset_control *rst;
};

static int aic_sid_read(void *context, unsigned int offset, void *data,
			size_t bytes)
{
	struct aic_sid *sid = context;
	u32 val, pos, idle = 0;
	u8 *pb, *ps, *pe;

	pr_debug("sid read: offset %d bytes %lu\n", offset, bytes);

	ps = (u8 *)data;
	pe = ps + bytes;

	val = readl(sid->base + SID_REG_VERSION);
	if (0x200 != val && 0x201 != val)
		idle = 2;

	val = readl(sid->base + SID_REG_CTL);
	if (((val & SID_STATUS_MSK) >> SID_STATUS_OFS) == idle) {
		pos = (u32)offset;
		while (ps < pe) {
			val = readl(sid->base + SID_REG_SRAM + (pos & (~0x3)));
			pb = (u8 *)&val + (pos % 4);
			do {
				*ps = *pb;
				ps++;
				pb++;
				pos++;
			} while ((ps < pe) && (pos % 4));
		}
	} else {
		pr_err("Error, SID is not ready.\n");
		return -EFAULT;
	}

	return 0;
}

static int aic_sid_probe(struct platform_device *pdev)
{
	struct aic_sid *sid;
	struct device *dev = &pdev->dev;
	struct resource *res;
	struct nvmem_config *nvmem_cfg;
	struct nvmem_device *nvmem;
	int ret;

	sid = devm_kzalloc(dev, sizeof(*sid), GFP_KERNEL);
	if (!sid)
		return -ENOMEM;

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	sid->base = devm_ioremap_resource(dev, res);
	if (IS_ERR(sid->base))
		return PTR_ERR(sid->base);

	sid->clk = devm_clk_get(&pdev->dev, NULL);
	if (IS_ERR(sid->clk)) {
		dev_err(&pdev->dev, "clocks not configured!\n");
		return PTR_ERR(sid->clk);
	}

	ret = clk_prepare_enable(sid->clk);
	if (ret) {
		dev_err(&pdev->dev, "enable clk failed!\n");
		return -EFAULT;
	}

	sid->rst = devm_reset_control_get(&pdev->dev, NULL);
	if (!IS_ERR(sid->rst)) {
		ret = reset_control_deassert(sid->rst);
		if (ret) {
			dev_err(&pdev->dev, "reset dassert failed!\n");
			return -EFAULT;
		}
	}

	nvmem_cfg = devm_kzalloc(dev, sizeof(*nvmem_cfg), GFP_KERNEL);
	if (!nvmem_cfg)
		return -ENOMEM;

	nvmem_cfg->dev = dev;
	nvmem_cfg->name = "aic-efuse";
	nvmem_cfg->read_only = true;
	nvmem_cfg->size = resource_size(res);
	nvmem_cfg->word_size = 1;
	nvmem_cfg->stride = 4;
	nvmem_cfg->priv = sid;
	nvmem_cfg->reg_read = aic_sid_read;
	nvmem_cfg->add_legacy_fixed_of_cells = true;
	nvmem = devm_nvmem_register(dev, nvmem_cfg);
	if (IS_ERR(nvmem))
		return PTR_ERR(nvmem);

	platform_set_drvdata(pdev, sid);

	return PTR_ERR_OR_ZERO(nvmem);
}

#ifdef CONFIG_PM_SLEEP
static int aic_sid_suspend(struct device *dev)
{
	struct aic_sid *sid = dev_get_drvdata(dev);

	clk_disable_unprepare(sid->clk);

	return 0;
}

static int aic_sid_resume(struct device *dev)
{
	struct aic_sid *sid = dev_get_drvdata(dev);

	clk_prepare_enable(sid->clk);

	return 0;
}
#endif /* CONFIG_PM_SLEEP */

static const struct dev_pm_ops aic_sid_pm_ops = {
#ifdef CONFIG_PM_SLEEP
	SET_SYSTEM_SLEEP_PM_OPS(aic_sid_suspend, aic_sid_resume)
#endif
};

static const struct of_device_id aic_sid_of_match[] = {
	{ .compatible = "artinchip,aic-sid-v1.0" },
	{ .compatible = "artinchip,aic-sid-v2.1" },
	{/* sentinel */},
};
MODULE_DEVICE_TABLE(of, aic_sid_of_match);

static struct platform_driver aic_sid_driver = {
	.probe = aic_sid_probe,
	.driver = {
		.name = "artinchip-sid",
		.pm		= &aic_sid_pm_ops,
		.of_match_table = aic_sid_of_match,
	},
};

static int __init sid_init(void)
{
	return platform_driver_register(&aic_sid_driver);
}
subsys_initcall(sid_init);

static void __exit sid_exit(void)
{
	return platform_driver_unregister(&aic_sid_driver);
}
module_exit(sid_exit);

MODULE_AUTHOR("Dehuang Wu <dehuang.wu@artinchip.com>");
MODULE_DESCRIPTION("Artinchip SID Driver");
MODULE_LICENSE("GPL");
