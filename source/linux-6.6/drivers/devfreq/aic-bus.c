// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2026, ArtInChip Technology Co., Ltd
 */

#include <linux/clk.h>
#include <linux/devfreq.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pm_opp.h>
#include <linux/slab.h>

struct aic_bus {
	struct devfreq_dev_profile profile;
	struct devfreq *devfreq;
	struct clk *clk;
};

static int aic_bus_target(struct device *dev, unsigned long *freq, u32 flags)
{
	struct dev_pm_opp *opp;

	opp = devfreq_recommended_opp(dev, freq, flags);
	if (IS_ERR(opp))
		return PTR_ERR(opp);
	dev_pm_opp_put(opp);

	return dev_pm_opp_set_rate(dev, *freq);
}

static int aic_bus_get_cur_freq(struct device *dev, unsigned long *freq)
{
	struct aic_bus *priv = dev_get_drvdata(dev);

	*freq = clk_get_rate(priv->clk);

	return 0;
}

static int aic_bus_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct aic_bus *priv;
	int ret;

	priv = devm_kzalloc(dev, sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;

	priv->clk = devm_clk_get(dev, "bus");
	if (IS_ERR(priv->clk))
		return dev_err_probe(dev, PTR_ERR(priv->clk),
				     "failed to get bus clock\n");

	platform_set_drvdata(pdev, priv);

	ret = devm_pm_opp_of_add_table(dev);
	if (ret)
		return dev_err_probe(dev, ret, "failed to add OPP table\n");

	priv->profile.target = aic_bus_target;
	priv->profile.get_cur_freq = aic_bus_get_cur_freq;
	priv->profile.initial_freq = clk_get_rate(priv->clk);
	priv->profile.is_cooling_device =
		of_property_read_bool(dev->of_node, "#cooling-cells");

	priv->devfreq = devm_devfreq_add_device(dev, &priv->profile,
						DEVFREQ_GOV_PERFORMANCE, NULL);
	if (IS_ERR(priv->devfreq))
		return dev_err_probe(dev, PTR_ERR(priv->devfreq),
				     "failed to add devfreq device\n");

	return 0;
}

static const struct of_device_id aic_bus_of_match[] = {
	{ .compatible = "artinchip,bus" },
	{ /* end */ },
};
MODULE_DEVICE_TABLE(of, aic_bus_of_match);

static struct platform_driver aic_bus_driver = {
	.probe = aic_bus_probe,
	.driver = {
		.name = "aic-bus-devfreq",
		.of_match_table = aic_bus_of_match,
	},
};
module_platform_driver(aic_bus_driver);

MODULE_DESCRIPTION("ArtInChip AIC system bus DEVFREQ driver");
MODULE_LICENSE("GPL");
