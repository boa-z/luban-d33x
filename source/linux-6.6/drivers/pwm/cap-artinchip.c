// SPDX-License-Identifier: GPL-2.0-only
/*
 * PWM driver of ArtInChip SoC
 *
 * Copyright (C) 2020-2022 ArtInChip Technology Co., Ltd.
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
#include <linux/time.h>
#include <linux/wait.h>

#define AIC_CAP_NAME			"aic-cap"

#define CAP_CNT_V			0x000
#define CAP_CNT_PRDV			0x008
#define CAP_CNT_CMPV			0x00C
#define CAP_CNT_PRDV_SH			0x010
#define CAP_CNT_CMPV_SH			0x014
#define CAP_CONF1			0x018
#define CAP_CONF2			0x01C
#define CAP_INT_EN			0x020
#define CAP_FLG				0x024
#define CAP_FLG_CLR			0x028
#define CAP_IN_FLT			0x030
#define CAP_FIFO0_CTL			0x038
#define CAP_FIFO1_CTL			0x03C
#define CAP_EVNT0_FIFO			0x040
#define CAP_EVNT1_FIFO			0x044
#define CAP_VER				0x0FC

/* CAP_CONF1 */
#define CAP_EVENT0_POL_MASK		GENMASK(1, 0)
#define CAP_EVENT0_POL_SHIFT		0
#define CAP_EVENT0_EN_MASK		GENMASK(2, 2)
#define CAP_EVENT0_EN_SHIFT		2
#define CAP_EVENT1_POL_MASK		GENMASK(5, 4)
#define CAP_EVENT1_POL_SHIFT		4
#define CAP_EVENT1_EN_MASK		GENMASK(6, 6)
#define CAP_EVENT1_EN_SHIFT		6

/* CAP_CONF2 */
#define CAP_CNT_EN_MASK			GENMASK(4, 4)
#define CAP_CNT_EN_SHIFT		4

/* CAP_FIFO0_CTL */
#define CAP_FIFO0_DMA_EN_MASK		GENMASK(3, 3)
#define CAP_FIFO0_DMA_EN_SHIFT		3
#define CAP_FIFO0_TH_MASK		GENMASK(6, 4)
#define CAP_FIFO0_TH_SHIFT		4
#define CAP_FIFO0_FRZ_EN_MASK		GENMASK(2, 2)
#define CAP_FIFO0_FRZ_EN_SHIFT		2
#define CAP_FIFO0_FLUSH_MASK		GENMASK(1, 1)
#define CAP_FIFO0_FLUSH_SHIFT		1
#define CAP_FIFO0_EN_MASK		GENMASK(0, 0)
#define CAP_FIFO0_EN_SHIFT		0

/* CAP_INT_EN */
#define CAP_EVNT0_INT_EN_MASK		GENMASK(1, 1)
#define CAP_EVNT0_INT_EN_SHIFT		1
#define CAP_FIFO0_INT_EN_MASK		GENMASK(8, 8)
#define CAP_FIFO0_INT_EN_SHIFT		8


/* CAP_FLG */
#define CAP_INT_FLG			BIT(0)
#define CAP_EVNT0_FLG			BIT(1)
#define CAP_EVNT1_FLG			BIT(2)
#define CAP_CNT_OVFL_FLG		BIT(5)
#define CAP_CNT_PRD_FLG			BIT(6)
#define CAP_CNT_CMP_FLG			BIT(7)
#define CAP_FIFO0_FLG			BIT(8)
#define CAP_FIFO0_OVFL_FLG		BIT(9)
#define CAP_FIFO0_UDFL_FLG		BIT(10)
#define CAP_FIFO1_FLG			BIT(11)
#define CAP_FIFO1_OVFL_FLG		BIT(12)
#define CAP_FIFO1_UDFL_FLG		BIT(13)

#define CAP_FIFO_DEFAULT_TH		2

struct aic_cap_data {
	u32 val[2];
	u32 flag;
	struct mutex lock;
	wait_queue_head_t wait;
};

struct aic_cap_chip {
	struct pwm_chip chip;
	struct attribute_group attrs;
	struct aic_cap_data data;
	unsigned long clk_rate;
	void __iomem *regs;
	struct clk *clk;
	struct clk *clk_cap;
	struct reset_control *rst;
	u32 irq;
};

static inline void cap_reg_config(void __iomem *base, u32 offset, u32 mask, u32 shift, u32 val)
{
    u32 cur;
    cur = readl((base + offset));
    setbits(val, mask, shift, cur);
    writel(cur, (base + offset));
}

static inline struct aic_cap_chip *to_aic_cap_dev(struct pwm_chip *chip)
{
	return container_of(chip, struct aic_cap_chip, chip);
}

static int aic_cap_init(struct pwm_chip *chip)
{
	struct aic_cap_chip *acap = to_aic_cap_dev(chip);

	/* set to rising edge sampling */
	cap_reg_config(acap->regs, CAP_CONF1, CAP_EVENT0_POL_MASK, CAP_EVENT0_POL_SHIFT, 0);

	/* set fifo related parameters */
	cap_reg_config(acap->regs, CAP_FIFO0_CTL, CAP_FIFO0_FRZ_EN_MASK, CAP_FIFO0_FRZ_EN_SHIFT, 1);
	cap_reg_config(acap->regs, CAP_FIFO0_CTL, CAP_FIFO0_TH_MASK, CAP_FIFO0_TH_SHIFT, CAP_FIFO_DEFAULT_TH);
	cap_reg_config(acap->regs, CAP_FIFO0_CTL, CAP_FIFO0_EN_MASK, CAP_FIFO0_EN_SHIFT, 1);
	cap_reg_config(acap->regs, CAP_INT_EN, CAP_FIFO0_INT_EN_MASK, CAP_FIFO0_INT_EN_SHIFT, 1);

	/* enable the cap event0 */
	cap_reg_config(acap->regs, CAP_CONF1, CAP_EVENT0_EN_MASK, CAP_EVENT0_EN_SHIFT, 1);

	return 0;
}

static int aic_cap_parse_dt(struct device *dev)
{
	int ret;
	struct device_node *np = dev->of_node;
	struct aic_cap_chip *acap = dev_get_drvdata(dev);

	ret = of_property_read_u32(np, "clock-rate", (u32 *)&acap->clk_rate);
	if (ret) {
		dev_warn(dev, "Can't parse clock-rate\n");
		return ret;
	}

	return 0;
}

static irqreturn_t aic_cap_isr(int irq, void *data)
{
	struct aic_cap_chip *acap = data;
	u32 stat;

	stat = readl(acap->regs + CAP_FLG);

	 if (stat & CAP_FIFO0_FLG) {

		acap->data.flag = 1;

		/* Store the data */
		acap->data.val[0] = readl((acap->regs + CAP_EVNT0_FIFO));
		acap->data.val[1] = readl((acap->regs + CAP_EVNT0_FIFO));

		/* Disable capture */
		cap_reg_config(acap->regs, CAP_CONF2, CAP_CNT_EN_MASK, CAP_CNT_EN_SHIFT, 0);

		/* Flush the fifo */
		cap_reg_config(acap->regs, CAP_FIFO0_CTL, CAP_FIFO0_FLUSH_MASK, CAP_FIFO0_FLUSH_SHIFT, 1);

		/* Clear the flag */
		writel(CAP_FIFO0_FLG, acap->regs + CAP_FLG_CLR);

		wake_up(&acap->data.wait);
	}

	return IRQ_HANDLED;
}

static int aic_cap_apply(struct pwm_chip *chip, struct pwm_device *pwm,
			     const struct pwm_state *state)
{
	return 0;
}

static int aic_pwm_capture(struct pwm_chip *chip, struct pwm_device *pwm,
			   struct pwm_capture *result, unsigned long timeout)
{
	struct aic_cap_chip *acap = to_aic_cap_dev(chip);
	struct device *dev = acap->chip.dev;
	int ret;

	mutex_lock(&acap->data.lock);
	acap->data.flag = 0;

	/* Enable capture */
	cap_reg_config(acap->regs, CAP_CONF2, CAP_CNT_EN_MASK, CAP_CNT_EN_SHIFT, 1);

	ret = wait_event_interruptible_timeout(acap->data.wait, acap->data.flag != 0,
					       msecs_to_jiffies(timeout));

	if (ret == 0) {
		ret = -ETIMEDOUT;
		dev_err(dev, "wait interrupt time out\n");
		goto out;
	}

	dev_info(dev, "input freq:%ldHz\n", clk_get_rate(acap->clk) / (acap->data.val[1]- acap->data.val[0]));

	mutex_unlock(&acap->data.lock);

	return 1;
out:
	/* Disable capture */
	cap_reg_config(acap->regs, CAP_CONF2, CAP_CNT_EN_MASK, CAP_CNT_EN_SHIFT, 0);

	mutex_unlock(&acap->data.lock);

	return ret;
}


static const struct pwm_ops aic_cap_ops = {
	.apply = aic_cap_apply,
	.capture = aic_pwm_capture,
	.owner = THIS_MODULE,
};

static const struct of_device_id aic_cap_of_match[] = {
	{ .compatible = "artinchip,aic-cap-v1.0" },
	{},
};
MODULE_DEVICE_TABLE(of, aic_cap_of_match);

static int aic_cap_probe(struct platform_device *pdev)
{
	struct aic_cap_chip *acap;
	int ret;
	int irq;

	acap = devm_kzalloc(&pdev->dev,
			sizeof(struct aic_cap_chip), GFP_KERNEL);
	if (!acap)
		return -ENOMEM;

	platform_set_drvdata(pdev, acap);

	acap->regs = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(acap->regs))
		return PTR_ERR(acap->regs);

	ret = aic_cap_parse_dt(&pdev->dev);
	if (ret)
		return ret;

	acap->clk = devm_clk_get(&pdev->dev, "cap");
	if (IS_ERR(acap->clk)) {
		dev_err(&pdev->dev, "Failed to get acap clk\n");
		return PTR_ERR(acap->clk);
	}

	acap->clk_cap = devm_clk_get(&pdev->dev, "cap_sdfm");
	if (IS_ERR(acap->clk_cap)) {
		dev_err(&pdev->dev, "Failed to get cap_sdfm clk\n");
		return PTR_ERR(acap->clk_cap);
	}

	ret = clk_set_rate(acap->clk_cap, acap->clk_rate);
	if (ret) {
		dev_err(&pdev->dev, "Failed to set clk_rate %ld\n",
			acap->clk_rate);
		return ret;
	}

	ret = clk_prepare_enable(acap->clk);
	if (ret < 0) {
		dev_err(&pdev->dev, "clk_prepare_enable() failed: %d\n", ret);
		return ret;
	}

	acap->rst = devm_reset_control_get_optional_shared(&pdev->dev, NULL);
	if (IS_ERR(acap->rst)) {
		ret = PTR_ERR(acap->rst);
		goto out_disable_clk;
	}
	reset_control_deassert(acap->rst);

	irq = platform_get_irq(pdev, 0);
	if (irq < 0) {
		dev_err(&pdev->dev, "%s() Failed to get IRQ\n", __func__);
		ret = irq;
		goto out_disable_rst;
	}

	ret = devm_request_irq(&pdev->dev, irq, aic_cap_isr,
			       0, AIC_CAP_NAME, acap);
	if (ret < 0) {
		dev_err(&pdev->dev, "Failed to request IRQ %d\n", irq);
		goto out_disable_rst;
	}
	acap->irq = irq;

	acap->chip.dev = &pdev->dev;
	acap->chip.ops = &aic_cap_ops;
	acap->chip.of_xlate = of_pwm_xlate_with_flags;
	acap->chip.of_pwm_n_cells = 3;
	acap->chip.base = -1;
	acap->chip.npwm = 1;
	ret = pwmchip_add(&acap->chip);
	if (ret < 0) {
		dev_err(&pdev->dev, "pwmchip_add() failed: %d\n", ret);
		goto out_disable_rst;
	}

	ret = aic_cap_init(&acap->chip);
	if (ret)
		goto out_pwmchip_remove;

	init_waitqueue_head(&acap->data.wait);
	mutex_init(&acap->data.lock);

	dev_info(&pdev->dev, "ArtInChip cap Loaded.\n");
	return 0;

out_pwmchip_remove:
	pwmchip_remove(&acap->chip);
out_disable_rst:
	reset_control_assert(acap->rst);
out_disable_clk:
	clk_disable_unprepare(acap->clk);
	return ret;
}

static int aic_cap_remove(struct platform_device *pdev)
{
	struct aic_cap_chip *acap = platform_get_drvdata(pdev);

	pwmchip_remove(&acap->chip);

	free_irq(acap->irq, acap);
	reset_control_assert(acap->rst);
	clk_disable_unprepare(acap->clk);

	return 0;
}

#ifdef CONFIG_PM
int aic_cap_suspend(struct device *dev)
{
	struct aic_cap_chip *acap = dev_get_drvdata(dev);

	reset_control_assert(acap->rst);
	clk_disable_unprepare(acap->clk);

	return 0;
}
EXPORT_SYMBOL(aic_cap_suspend);

int aic_cap_resume(struct device *dev)
{
	int ret = 0;
	struct aic_cap_chip *acap = dev_get_drvdata(dev);

	ret = clk_set_rate(acap->clk_cap, acap->clk_rate);
	if (ret) {
		dev_err(dev, "Failed to set clk_rate %ld\n",
			acap->clk_rate);
		return ret;
	}

	ret = clk_prepare_enable(acap->clk);
	if (ret < 0) {
		dev_err(dev, "clk_prepare_enable() failed: %d\n", ret);
		return ret;
	}

	reset_control_deassert(acap->rst);

	ret = aic_cap_init(&acap->chip);
	if (ret) {
		dev_err(dev, "cap reinit failed: %d\n", ret);
		return ret;
	}

	return 0;
}
EXPORT_SYMBOL(aic_cap_resume);

static const struct dev_pm_ops aic_cap_dev_pm_ops = {
	SET_SYSTEM_SLEEP_PM_OPS(aic_cap_suspend, aic_cap_resume)
};
#endif

static struct platform_driver aic_cap_driver = {
	.driver = {
		.name = AIC_CAP_NAME,
		.of_match_table = aic_cap_of_match,
#ifdef CONFIG_PM
		.pm = &aic_cap_dev_pm_ops,
#endif
	},
	.probe = aic_cap_probe,
	.remove = aic_cap_remove,
};
module_platform_driver(aic_cap_driver);

MODULE_AUTHOR("zrq <ruiqi.zheng@artinchip.com>");
MODULE_DESCRIPTION("CAP driver of ArtInChip SoC");
MODULE_LICENSE("GPL");
