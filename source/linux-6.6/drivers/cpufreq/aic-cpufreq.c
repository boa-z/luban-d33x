// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2026, ArtInChip Technology Co., Ltd
 *
 * AIC CPU frequency driver.
 *
 */

#include <linux/clk.h>
#include <linux/cpufreq.h>
#include <linux/cpumask.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pm_opp.h>
#include <linux/slab.h>

struct aic_cpufreq {
	struct device *cpu_dev;
	struct clk *clk;
	struct cpufreq_frequency_table *freq_table;
	cpumask_t cpus;
};

static struct aic_cpufreq aic_cpufreq_data;

static int aic_cpufreq_set_target(struct cpufreq_policy *policy,
				  unsigned int index)
{
	unsigned long freq = policy->freq_table[index].frequency * 1000;

	return clk_set_rate(policy->clk, freq);
}

static int aic_cpufreq_init(struct cpufreq_policy *policy)
{
	policy->clk = aic_cpufreq_data.clk;
	policy->dvfs_possible_from_any_cpu = true;
	cpufreq_generic_init(policy, aic_cpufreq_data.freq_table, 1000 * 1000);

	return 0;
}

static struct cpufreq_driver aic_cpufreq_driver = {
	.flags		= CPUFREQ_NEED_INITIAL_FREQ_CHECK |
			  CPUFREQ_IS_COOLING_DEV,
	.verify		= cpufreq_generic_frequency_table_verify,
	.target_index	= aic_cpufreq_set_target,
	.get		= cpufreq_generic_get,
	.init		= aic_cpufreq_init,
	.name		= "aic-cpufreq",
	.attr		= cpufreq_generic_attr,
};

static int aic_cpufreq_probe(struct platform_device *pdev)
{
	struct device *cpu_dev;
	struct clk *clk;
	int ret;

	cpu_dev = get_cpu_device(0);
	if (!cpu_dev)
		return -EPROBE_DEFER;

	clk = devm_clk_get(&pdev->dev, "cpu");
	if (IS_ERR(clk))
		return dev_err_probe(&pdev->dev, PTR_ERR(clk),
				     "failed to get CPU clock\n");

	cpumask_copy(&aic_cpufreq_data.cpus, cpu_possible_mask);
	ret = dev_pm_opp_of_get_sharing_cpus(cpu_dev, &aic_cpufreq_data.cpus);
	if (ret)
		return dev_err_probe(&pdev->dev, ret,
				     "failed to get shared CPUs\n");

	ret = dev_pm_opp_of_cpumask_add_table(&aic_cpufreq_data.cpus);
	if (ret)
		return dev_err_probe(&pdev->dev, ret, "failed to add OPP table\n");

	ret = dev_pm_opp_init_cpufreq_table(cpu_dev,
					    &aic_cpufreq_data.freq_table);
	if (ret) {
		dev_err_probe(&pdev->dev, ret, "failed to init cpufreq table\n");
		goto remove_table;
	}

	aic_cpufreq_data.cpu_dev = cpu_dev;
	aic_cpufreq_data.clk = clk;

	ret = cpufreq_register_driver(&aic_cpufreq_driver);
	if (ret) {
		dev_err_probe(&pdev->dev, ret, "failed to register driver\n");
		goto free_table;
	}

	return 0;

free_table:
	dev_pm_opp_free_cpufreq_table(cpu_dev, &aic_cpufreq_data.freq_table);
remove_table:
	dev_pm_opp_of_cpumask_remove_table(&aic_cpufreq_data.cpus);
	return ret;
}

static void aic_cpufreq_remove(struct platform_device *pdev)
{
	cpufreq_unregister_driver(&aic_cpufreq_driver);
	dev_pm_opp_free_cpufreq_table(aic_cpufreq_data.cpu_dev,
				      &aic_cpufreq_data.freq_table);
	dev_pm_opp_of_cpumask_remove_table(&aic_cpufreq_data.cpus);
}

static const struct of_device_id aic_cpufreq_match[] = {
	{ .compatible = "artinchip,aic-cpufreq" },
	{ }
};
MODULE_DEVICE_TABLE(of, aic_cpufreq_match);

static struct platform_driver aic_cpufreq_platform_driver = {
	.probe		= aic_cpufreq_probe,
	.remove_new	= aic_cpufreq_remove,
	.driver		= {
		.name		= "aic-cpufreq",
		.of_match_table	= aic_cpufreq_match,
	},
};

module_platform_driver(aic_cpufreq_platform_driver);

MODULE_DESCRIPTION("ArtInChip AIC CPU frequency driver");
MODULE_LICENSE("GPL");
