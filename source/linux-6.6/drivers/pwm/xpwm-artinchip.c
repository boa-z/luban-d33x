// SPDX-License-Identifier: GPL-2.0-only
/*
 * PWM driver of ArtInChip SoC
 *
 * Copyright (C) 2022-2026 ArtInChip Technology Co., Ltd.
 * Authors:  zrq <ruiqi.zheng@artinchip.com>
 */

#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/interrupt.h>
#include <linux/pwm.h>
#include <linux/io.h>
#include <linux/err.h>
#include <linux/clk.h>
#include <linux/reset.h>
#include <linux/of_device.h>
#include <linux/pm.h>

#define AIC_XPWM_NAME				"aic-xpwm"

#define PWM_CONF				0x000
#define PWM_CH_CONF				0x004
#define XPWM_STS_FLAG				0x008
#define XPWM_INT_EN				0x00C
#define XPWM_FIFO_FLUSH				0x010
#define XPWM_RESUME				0x014
#define PUL_THR_RS				0x018
#define XPWM_FIFO				0x020
#define XPWM_PUL_STA				0x024
#define XPWM_CNT_STA				0x028
#define XPWM_PRDV				0x050
#define PUL_CNT					0x054
#define PUL_THR					0x058
#define XPWM_CMPV				0x060
#define XPWM_VER				0x0FC

/* PWM_CONF */
#define PWM_CONF_CLKDIV_MAX			0x3FF
#define PWM_CONF_CLK_DIV_SHIFT			16
#define PWM_CONF_XPWM_CNT_EN_SHIFT		0
#define PWM_CONF_XPWM_MOD_SHIFT			1
#define XPWM_CNT_EN				BIT(0)
#define XPWM_MOD				BIT(1)
#define XPWM_RESUME_EN				BIT(2)
#define XPWM_FIFO_EN				BIT(4)
#define PUL_STA_EN				BIT(5)
#define XPWM_DMA_EN				BIT(6)
#define PUL_LIMIT_EN				BIT(7)
#define PWM_CONF_XPWM_FIFO_TH_SHIFT		8
#define XPWM_FIFO_TH_DEFAULT_VALUE		0xC

/* PWM_CH_CONF */
#define XPWM_INV_EN				BIT(1)
#define XPWM_IDLE				BIT(2)

/* XPWM_INT_EN */
#define XPWM_INT_EN_MASK			0x1FF
#define CNT_ZRO_INT_EN_SHIFT			0
#define CNT_PRD_INT_EN_SHIFT			1
#define REG_UPDT_INT_EN_SHIFT			2
#define FIFO_AVAL_INT_EN_SHIFT			3
#define FIFO_UDFL_INT_EN_SHIFT			4
#define FIFO_OVFL_INT_EN_SHIFT			5
#define XPWM_FRC_PUL_INT_EN_SHIFT		6
#define XPWM_PUL_LIMIT_INT_EN_SHIFT		7
#define CNT_CMP_INT_EN_SHIFT			8

/* XPWM_STS_FLAG */
#define CNT_ZRO_FLG_SHIFT			0
#define CNT_PRD_FLG_SHIFT			1
#define REG_UPDT_FLG_SHIFT			2
#define FIFO_AVAL_FLG_SHIFT			3
#define FIFO_UDFL_FLG_SHIFT			4
#define FIFO_OVFL_FLG_SHIFT			5
#define XPWM_FRC_PUL_FLG_SHIFT			6
#define XPWM_PUL_LIMIT_FLG_SHIFT		7
#define CNT_CMP_FLG_SHIFT			8

#define XPWM_FIFO_MIN				1
#define XPWM_FIFO_MAX				8

#define XPWM_PRD_MAX				0xFFFFFFFF
#define XPWM_DEFAULT_TB_CLK_RATE		24000000
#define NSEC_PER_SE				1000000000

struct aic_xpwm_arg {
	bool available;
	bool xpwm_mode;
	u32 tb_clk_rate;
	u32 freq;
	u32 duty;
	u32 period;
	bool def_level;
	enum pwm_polarity polarity;
};

struct aic_xpwm_chip {
	struct pwm_chip chip;
	struct attribute_group attrs;
	struct aic_xpwm_arg args;
	unsigned long pll_rate;
	unsigned long clk_rate;
	void __iomem *regs;
	struct clk *clk;
	struct clk *set_rate;
	struct reset_control *rst;
	u32 irq;
};

static void xpwm_reg_enable(void __iomem *base, int offset, int bit, int enable)
{
	int tmp;

	tmp = readl(base + offset);
	tmp &= ~bit;
	if (enable)
		tmp |= bit;

	writel(tmp, base + offset);
}

static inline struct aic_xpwm_chip *to_aic_xpwm_dev(struct pwm_chip *chip)
{
	return container_of(chip, struct aic_xpwm_chip, chip);
}

static int aic_xpwm_init(struct pwm_chip *chip)
{
	struct aic_xpwm_chip *xpwm = to_aic_xpwm_dev(chip);
	struct aic_xpwm_arg *arg = &xpwm->args;
	u32 div = 0;
	u32 action, polartity;

	if (xpwm->clk_rate == arg->tb_clk_rate)
		div = 0;
	else
		div = xpwm->clk_rate / arg->tb_clk_rate - 1;

	if (div > PWM_CONF_CLKDIV_MAX) {
		dev_err(chip->dev, "clkdiv %d is too big\n", div);
		return -ERANGE;
	}

	writel(div << PWM_CONF_CLK_DIV_SHIFT, xpwm->regs + PWM_CONF);

	action = (arg->def_level > 0) ? 1 : 0;
	polartity = (arg->polarity > 0) ? 1 : 0;
	xpwm_reg_enable(xpwm->regs, PWM_CH_CONF, XPWM_IDLE, action);
	xpwm_reg_enable(xpwm->regs, PWM_CH_CONF, XPWM_INV_EN, arg->polarity);

	if (arg->xpwm_mode) {
		xpwm_reg_enable(xpwm->regs, PWM_CONF, XPWM_MOD, 1);//XPWM
	} else {
		xpwm_reg_enable(xpwm->regs, PWM_CONF, XPWM_MOD, 0);//PWM
	}

	return 0;
}

static int aic_xpwm_en(struct pwm_chip *chip, u8 en)
{
	struct aic_xpwm_chip *xpwm = to_aic_xpwm_dev(chip);

	xpwm_reg_enable(xpwm->regs, PWM_CONF, XPWM_CNT_EN, en);

	return 0;
}

static void aic_xpwm_save_state(struct aic_xpwm_chip *xpwm)
{
	u32 saved_conf = readl(xpwm->regs + PWM_CONF);
	u32 saved_prdv = readl(xpwm->regs + XPWM_PRDV);
	u32 saved_cmpv = readl(xpwm->regs + XPWM_CMPV);
	u32 saved_ch_conf = readl(xpwm->regs + PWM_CH_CONF);

	xpwm->args.period = saved_prdv;
	xpwm->args.duty = saved_cmpv;
	xpwm->args.available = !!(saved_conf & XPWM_CNT_EN);
	if (saved_ch_conf & XPWM_INV_EN)
		xpwm->args.polarity = PWM_POLARITY_INVERSED;
	else
		xpwm->args.polarity = PWM_POLARITY_NORMAL;
	xpwm->args.def_level = !!(saved_ch_conf & XPWM_IDLE);
}

static void aic_xpwm_restore_state(struct aic_xpwm_chip *xpwm)
{
	if (!xpwm->args.available || xpwm->args.period == 0)
		return;

	writel(xpwm->args.period, xpwm->regs + XPWM_PRDV);
	writel(xpwm->args.duty, xpwm->regs + XPWM_CMPV);
	aic_xpwm_en(&xpwm->chip, 1);
}

static int aic_xpwm_get_state(struct pwm_chip *chip, struct pwm_device *pwm,
			       struct pwm_state *state)
{
	struct aic_xpwm_chip *xpwm = to_aic_xpwm_dev(chip);
	u32 conf, prdv, cmpv, ch_conf;
	u64 tmp;

	conf = readl(xpwm->regs + PWM_CONF);
	prdv = readl(xpwm->regs + XPWM_PRDV);
	cmpv = readl(xpwm->regs + XPWM_CMPV);
	ch_conf = readl(xpwm->regs + PWM_CH_CONF);

	state->enabled = !!(conf & XPWM_CNT_EN);
	state->polarity = (ch_conf & XPWM_INV_EN) ? PWM_POLARITY_INVERSED
						  : PWM_POLARITY_NORMAL;

	if (prdv > 0 && xpwm->args.tb_clk_rate > 0) {
		tmp = (u64)prdv * NSEC_PER_SEC;
		do_div(tmp, xpwm->args.tb_clk_rate);
		state->period = (unsigned int)tmp;

		tmp = (u64)cmpv * NSEC_PER_SEC;
		do_div(tmp, xpwm->args.tb_clk_rate);
		state->duty_cycle = (unsigned int)tmp;
	} else {
		state->period = 0;
		state->duty_cycle = 0;
	}

	return 0;
}

static int aic_xpwm_cal_prd_duty(struct pwm_chip *chip, u32 duty_ns, u32 period_ns)
{
	struct aic_xpwm_chip *xpwm = to_aic_xpwm_dev(chip);
	struct aic_xpwm_arg *arg = &xpwm->args;
	u32 prd = 0;
	u64 duty = 0;

	arg->freq = NSEC_PER_SEC / period_ns;
	prd = arg->tb_clk_rate / arg->freq;

	if (prd > XPWM_PRD_MAX) {
		dev_err(chip->dev, "period %d is too big\n", prd);
		return -ERANGE;
	}
	arg->period = prd;

	duty = (u64)duty_ns * (u64)prd;
	do_div(duty, period_ns);
	if (duty == prd)
	    duty--;

	arg->duty = (u32)duty;

	return 0;
}

static ssize_t pulse_store(struct device *dev, struct device_attribute *attr,
			    const char *buf, size_t len)
{
	struct aic_xpwm_chip *xpwm = dev_get_drvdata(dev);
	u32 prd_ns = 0, duty_ns = 0, pulse_cnt = 0, ret = 0;

	if (len < 3) {
		dev_err(dev, "The input string maybe too short: %s", buf);
		return -EINVAL;
	}
	dev_dbg(dev, "Input argument: %s", buf);

	ret = sscanf(buf, "%u %u %u\n", &prd_ns, &duty_ns, &pulse_cnt);
	if (ret < 3) {
		dev_err(dev, "There are not enough valid argument");
		return -EINVAL;
	}

	aic_xpwm_en(&xpwm->chip, 0);

	if (aic_xpwm_cal_prd_duty(&xpwm->chip, duty_ns, prd_ns))
		return -ERANGE;

	dev_info(dev, "period:%d duty:%d pulse_cnt:%d\n", xpwm->args.period, xpwm->args.duty, pulse_cnt);
	writel(xpwm->args.period, xpwm->regs + XPWM_PRDV);
	writel(xpwm->args.duty, xpwm->regs + XPWM_CMPV);

	if (xpwm->args.xpwm_mode)
		writel(pulse_cnt, xpwm->regs + PUL_CNT);

	aic_xpwm_en(&xpwm->chip, 1);

	return len;
}
static DEVICE_ATTR_WO(pulse);

static struct attribute *aic_xpwm_attr[] = {
	&dev_attr_pulse.attr,
	NULL
};

static int aic_xpwm_cfg_clocks_from_dt(struct device *dev,
											struct aic_xpwm_chip *xpwm)
{
	int ret;
	int len;
	const char *clock_names = of_get_property(dev->of_node, "clock-names", &len);

	if (!clock_names) {
		dev_err(dev, "No clock-names property found\n");
		return -ENODEV;
	}

	if (strncmp(clock_names, "xpwm", 4) == 0) {

		xpwm->clk = devm_clk_get(dev, "xpwm");
		if (IS_ERR(xpwm->clk)) {
			dev_err(dev, "Failed to get xpwm clk\n");
			return PTR_ERR(xpwm->clk);
		}

		xpwm->set_rate = devm_clk_get(dev, "xpwm_sdfm");

		if (IS_ERR(xpwm->set_rate)) {
			dev_info(dev, "Unable to obtain xpwm_sdfm clk, use xpwm clk to set rate.\n");
			xpwm->set_rate = xpwm->clk;
		} else {
			dev_info(dev, "Successfully obtain xpwm_sdfm clk, use xpwm_sdfm clk to set rate.\n");
		}
	} else if (strncmp(clock_names, "pwm", 3) == 0) {

		xpwm->clk = devm_clk_get(dev, "pwm");
		if (IS_ERR(xpwm->clk)) {
			dev_err(dev, "Failed to get pwm clk\n");
			return PTR_ERR(xpwm->clk);
		}

		xpwm->set_rate = devm_clk_get(dev, "pwm_sdfm");

		if (IS_ERR(xpwm->set_rate)) {
			dev_info(dev, "Unable to obtain pwm_sdfm clk, use pwm clk to set rate.\n");
			xpwm->set_rate = xpwm->clk;
		} else {
			dev_info(dev, "Successfully obtain pwm_sdfm clk, use pwm_sdfm clk to set rate.\n");
		}

	} else {
		dev_err(dev, "Unsupported clock name: %s\n", clock_names);
		return -EINVAL;
	}

	ret = clk_set_rate(xpwm->set_rate, xpwm->clk_rate);
	if (ret) {
		dev_err(dev, "Failed to set clk_rate %ld\n",
			xpwm->clk_rate);
		return ret;
	}
	xpwm->clk_rate = clk_get_rate(xpwm->set_rate);
	if (xpwm->clk_rate == 0) {
		dev_err(dev, "Failed to get clk_rate %ld\n", xpwm->clk_rate);
		return -1;
	}

	dev_info(dev, "Actually clk rate:%ld\n", xpwm->clk_rate);

	return 0;
}


static int aic_xpwm_parse_dt(struct device *dev)
{
	int ret;
	struct device_node *np = dev->of_node;
	struct aic_xpwm_chip *xpwm = dev_get_drvdata(dev);

	ret = of_property_read_u32(np, "clock-rate", (u32 *)&xpwm->clk_rate);
	if (ret) {
		dev_warn(dev, "Can't parse clock-rate\n");
		return ret;
	}

	ret = of_property_read_u32(np, "aic,tb-clk-rate", (u32 *)&xpwm->args.tb_clk_rate);
	if (ret || (xpwm->args.tb_clk_rate == 0)) {
		dev_err(dev, "Invalid  tb-clk-rate %d\n", xpwm->args.tb_clk_rate);
		xpwm->args.tb_clk_rate = XPWM_DEFAULT_TB_CLK_RATE;
	}
	ret = of_property_read_u32(np, "aic,default-level", (u32 *)&xpwm->args.def_level);
	if (ret) {
		dev_dbg(dev, "def_level %d not exist\n", xpwm->args.def_level);
	}
	ret = of_property_read_u32(np, "aic,polarity", (u32 *)&xpwm->args.polarity);
	if (ret) {
		dev_dbg(dev, "polarity %d not exist\n", xpwm->args.polarity);
	}

	ret = of_property_read_bool(np, "aic,xpwm-mode");
	if (ret)
		xpwm->args.xpwm_mode = 1;
	else
		xpwm->args.xpwm_mode = 0;

	ret = aic_xpwm_cfg_clocks_from_dt(dev, xpwm);
	if (ret) {
		dev_err(dev, "Clocks configuration error!\n");
		return ret;
	}

	return 0;
}

static irqreturn_t aic_xpwm_isr(int irq, void *dev_id)
{
	//struct aic_xpwm_chip *xpwm = dev_id;

	return IRQ_HANDLED;
}

static int aic_xpwm_apply(struct pwm_chip *chip, struct pwm_device *pwm,
			     const struct pwm_state *state)
{
	struct aic_xpwm_chip *xpwm = to_aic_xpwm_dev(chip);
	u32 pulse_temp = 10;

	/* set period and duty */
	if (aic_xpwm_cal_prd_duty(&xpwm->chip, state->duty_cycle, state->period))
		return -ERANGE;
	writel(xpwm->args.period, xpwm->regs + XPWM_PRDV);
	writel(xpwm->args.duty, xpwm->regs + XPWM_CMPV);
	if (xpwm->args.xpwm_mode)
		writel(pulse_temp, xpwm->regs + PUL_CNT);

	/* set polarity */
	xpwm_reg_enable(xpwm->regs, PWM_CH_CONF, XPWM_INV_EN, state->polarity);

	/* enable/disable */
	if (state->enabled)
		aic_xpwm_en(chip, 1);
	else
		aic_xpwm_en(chip, 0);

	return 0;
}

static const struct pwm_ops aic_xpwm_ops = {
	.apply = aic_xpwm_apply,
	.get_state = aic_xpwm_get_state,
	.owner = THIS_MODULE,
};

static const struct of_device_id aic_xpwm_of_match[] = {
	{ .compatible = "artinchip,aic-xpwm-v1.0" },
	{},
};
MODULE_DEVICE_TABLE(of, aic_xpwm_of_match);

static int aic_xpwm_probe(struct platform_device *pdev)
{
	struct aic_xpwm_chip *xpwm;
	bool uboot_logo_on;
	int ret;
	int irq;

	xpwm = devm_kzalloc(&pdev->dev,
			sizeof(struct aic_xpwm_chip), GFP_KERNEL);
	if (!xpwm)
		return -ENOMEM;

	platform_set_drvdata(pdev, xpwm);

	xpwm->regs = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(xpwm->regs))
		return PTR_ERR(xpwm->regs);

	ret = aic_xpwm_parse_dt(&pdev->dev);
	if (ret)
		return ret;

	uboot_logo_on = of_property_read_bool(pdev->dev.of_node, "aic,uboot-logo-backlight");

	ret = clk_prepare_enable(xpwm->clk);
	if (ret < 0) {
		dev_err(&pdev->dev, "clk_prepare_enable() failed: %d\n", ret);
		return ret;
	}

	/* Save PWM state configured by bootloader before reset clears it */
	if (uboot_logo_on)
		aic_xpwm_save_state(xpwm);

	xpwm->rst = devm_reset_control_get_optional_shared(&pdev->dev, NULL);
	if (IS_ERR(xpwm->rst)) {
		ret = PTR_ERR(xpwm->rst);
		goto out_disable_clk;
	}
	reset_control_deassert(xpwm->rst);

	irq = platform_get_irq(pdev, 0);
	if (irq < 0) {
		dev_err(&pdev->dev, "%s() Failed to get IRQ\n", __func__);
		ret = irq;
		goto out_disable_rst;
	}

	ret = devm_request_irq(&pdev->dev, irq, aic_xpwm_isr,
			       0, AIC_XPWM_NAME, xpwm);
	if (ret < 0) {
		dev_err(&pdev->dev, "Failed to request IRQ %d\n", irq);
		goto out_disable_rst;
	}
	xpwm->irq = irq;


	xpwm->attrs.attrs = aic_xpwm_attr;
	ret = sysfs_create_group(&pdev->dev.kobj, &xpwm->attrs);
	if (ret)
		goto out_disable_rst;

	xpwm->chip.dev = &pdev->dev;
	xpwm->chip.ops = &aic_xpwm_ops;
	xpwm->chip.of_xlate = of_pwm_xlate_with_flags;
	xpwm->chip.of_pwm_n_cells = 3;
	xpwm->chip.base = -1;
	xpwm->chip.npwm = 1;
	ret = pwmchip_add(&xpwm->chip);
	if (ret < 0) {
		dev_err(&pdev->dev, "pwmchip_add() failed: %d\n", ret);
		goto out_disable_rst;
	}

	ret = aic_xpwm_init(&xpwm->chip);
	if (ret)
		goto out_pwmchip_remove;

	/* Restore PWM state that bootloader configured, so backlight stays on */
	if (uboot_logo_on)
		aic_xpwm_restore_state(xpwm);

	dev_info(&pdev->dev, "ArtInChip XPWM Loaded.\n");
	return 0;

out_pwmchip_remove:
	pwmchip_remove(&xpwm->chip);
out_disable_rst:
	reset_control_assert(xpwm->rst);
out_disable_clk:
	clk_disable_unprepare(xpwm->clk);
	return ret;
}

static int aic_xpwm_remove(struct platform_device *pdev)
{
	struct aic_xpwm_chip *xpwm = platform_get_drvdata(pdev);

	pwmchip_remove(&xpwm->chip);

	reset_control_assert(xpwm->rst);
	clk_disable_unprepare(xpwm->clk);

	return 0;
}

#ifdef CONFIG_PM
int aic_xpwm_suspend(struct device *dev)
{
	struct aic_xpwm_chip *xpwm = dev_get_drvdata(dev);

	reset_control_assert(xpwm->rst);
	clk_disable_unprepare(xpwm->clk);

	return 0;
}
EXPORT_SYMBOL(aic_xpwm_suspend);

int aic_xpwm_resume(struct device *dev)
{
	int ret = 0;
	struct aic_xpwm_chip *xpwm = dev_get_drvdata(dev);

	ret = clk_set_rate(xpwm->set_rate, xpwm->clk_rate);
	if (ret) {
		dev_err(dev, "Failed to set clk_rate %ld\n", xpwm->clk_rate);
		return ret;
	}

	ret = clk_prepare_enable(xpwm->clk);
	if (ret < 0) {
		dev_err(dev, "clk_prepare_enable() failed: %d\n", ret);
		return ret;
	}

	reset_control_deassert(xpwm->rst);

	ret = aic_xpwm_init(&xpwm->chip);
	if (ret) {
		dev_err(dev, "xpwm reinit failed: %d\n", ret);
		return ret;
	}

	return 0;
}
EXPORT_SYMBOL(aic_xpwm_resume);

static const struct dev_pm_ops aic_xpwm_dev_pm_ops = {
	SET_SYSTEM_SLEEP_PM_OPS(aic_xpwm_suspend, aic_xpwm_resume)
};
#endif

static struct platform_driver aic_xpwm_driver = {
	.driver = {
		.name = AIC_XPWM_NAME,
		.of_match_table = aic_xpwm_of_match,
#ifdef CONFIG_PM
		.pm = &aic_xpwm_dev_pm_ops,
#endif
	},
	.probe = aic_xpwm_probe,
	.remove = aic_xpwm_remove,
};
module_platform_driver(aic_xpwm_driver);

MODULE_AUTHOR("zrq <ruiqi.zheng@artinchip.com>");
MODULE_DESCRIPTION("XPWM driver of ArtInChip SoC");
MODULE_LICENSE("GPL");
