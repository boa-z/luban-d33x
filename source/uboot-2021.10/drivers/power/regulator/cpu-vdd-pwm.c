// SPDX-License-Identifier: GPL-2.0+
/*
 * CPU VDD regulator driven by PWM duty cycle
 *
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 * Authors:  caifu.zhong <caifu.zhong@artinchip.com>
 */

#include <common.h>
#include <dm.h>
#include <log.h>
#include <pwm.h>
#include <dm/device_compat.h>
#include <power/regulator.h>

/*
 * The board inverts the PWM with an external feedback network, so the
 * duty cycle decreases as the requested voltage rises:
 *
 *   duty = period * (Vmax - Vtarget) / (Vmax - Vmin)
 */
struct cpu_vdd_pwm_priv {
	struct udevice *pwm;
	u32 channel;
	u32 period_ns;
	u32 tb_clk_rate;
	int volt_uv;
};

static int cpu_vdd_pwm_apply(struct udevice *dev, int uv)
{
	struct cpu_vdd_pwm_priv *priv = dev_get_priv(dev);
	struct dm_regulator_uclass_plat *uc_pdata;
	u32 min_uv, max_uv, range, period, duty;
	u64 val;
	int ret;

	uc_pdata = dev_get_uclass_plat(dev);
	min_uv = uc_pdata->min_uV;
	max_uv = uc_pdata->max_uV;

	if (!min_uv || max_uv <= min_uv) {
		dev_err(dev, "Invalid voltage range %u..%u\n", min_uv, max_uv);
		return -EINVAL;
	}

	if (uv < min_uv)
		uv = min_uv;
	if (uv > max_uv)
		uv = max_uv;

	range = max_uv - min_uv;

	period = priv->period_ns;
	if (!period) {
		/* One counter tick per mV */
		if (!priv->tb_clk_rate) {
			dev_err(dev, "No period and no aic,tb-clk-rate\n");
			return -EINVAL;
		}
		val = (u64)range * 1000000ULL / priv->tb_clk_rate;
		period = (u32)val;
	}

	val = (u64)period * (max_uv - uv) / range;
	duty = (u32)val;

	ret = pwm_set_config(priv->pwm, priv->channel, period, duty);
	if (ret) {
		dev_err(dev, "Failed to configure PWM: %d\n", ret);
		return ret;
	}

	priv->volt_uv = uv;
	return 0;
}

static int cpu_vdd_pwm_get_value(struct udevice *dev)
{
	struct cpu_vdd_pwm_priv *priv = dev_get_priv(dev);

	return priv->volt_uv;
}

static int cpu_vdd_pwm_set_value(struct udevice *dev, int uv)
{
	return cpu_vdd_pwm_apply(dev, uv);
}

static int cpu_vdd_pwm_set_enable(struct udevice *dev, bool enable)
{
	struct cpu_vdd_pwm_priv *priv = dev_get_priv(dev);

	return pwm_set_enable(priv->pwm, priv->channel, enable);
}

static int cpu_vdd_pwm_of_to_plat(struct udevice *dev)
{
	struct cpu_vdd_pwm_priv *priv = dev_get_priv(dev);
	struct ofnode_phandle_args args;
	u32 val;
	int ret;

	ret = dev_read_phandle_with_args(dev, "pwms", "#pwm-cells", 0, 0, &args);
	if (ret) {
		dev_err(dev, "Cannot get pwms phandle: %d\n", ret);
		return ret;
	}

	priv->channel = args.args[0];
	priv->period_ns = args.args[1];
	if (args.args[2]) {
		dev_err(dev, "PWM polarity flags must be 0\n");
		return -EINVAL;
	}

	ret = uclass_get_device_by_ofnode(UCLASS_PWM, args.node, &priv->pwm);
	if (ret) {
		dev_err(dev, "Cannot get PWM device: %d\n", ret);
		return ret;
	}

	if (!ofnode_read_u32(args.node, "aic,tb-clk-rate", &val))
		priv->tb_clk_rate = val;

	return 0;
}

static int cpu_vdd_pwm_probe(struct udevice *dev)
{
	struct cpu_vdd_pwm_priv *priv = dev_get_priv(dev);
	int init_uv, ret;

	ret = dev_read_u32(dev, "regulator-init-microvolt", &init_uv);
	if (ret) {
		dev_dbg(dev, "No regulator-init-microvolt, keep current\n");
		return 0;
	}

	ret = cpu_vdd_pwm_apply(dev, init_uv);
	if (ret)
		return ret;

	return pwm_set_enable(priv->pwm, priv->channel, true);
}

static const struct dm_regulator_ops cpu_vdd_pwm_ops = {
	.get_value = cpu_vdd_pwm_get_value,
	.set_value = cpu_vdd_pwm_set_value,
	.set_enable = cpu_vdd_pwm_set_enable,
};

static const struct udevice_id cpu_vdd_pwm_ids[] = {
	{ .compatible = "artinchip,cpu-vdd-pwm" },
	{}
};

U_BOOT_DRIVER(cpu_vdd_pwm) = {
	.name = "cpu_vdd_pwm",
	.id = UCLASS_REGULATOR,
	.of_match = cpu_vdd_pwm_ids,
	.ops = &cpu_vdd_pwm_ops,
	.of_to_plat = cpu_vdd_pwm_of_to_plat,
	.probe = cpu_vdd_pwm_probe,
	.priv_auto = sizeof(struct cpu_vdd_pwm_priv),
};
