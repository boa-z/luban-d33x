// SPDX-License-Identifier: GPL-2.0-only
/*
 * GPT driver of ArtInChip SoC
 *
 * Copyright (C) 2020-2026 ArtInChip Technology Co., Ltd.
 * Authors:  zrq <ruiqi.zheng@artinchip.com>
 */
#include <linux/clk.h>
#include <linux/clockchips.h>
#include <linux/clocksource.h>
#include <linux/init.h>
#include <linux/interrupt.h>
#include <linux/sched_clock.h>
#include <linux/slab.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/of_irq.h>
#include <linux/reset.h>
#ifdef CONFIG_PM
#include <linux/module.h>
#include <linux/platform_device.h>
#endif

#define AIC_GPT_NAME			"aic-gpt"
#define GPTIMER_DEFAULT_CYCLE		1000000

#define GPT_CTL				0x00
#define GPT_CLK				0x04
#define GPT_IRQ_EN			0x08
#define GPT_IRQ_STA			0x0C
#define GPT_CNTR			0x10
#define GPT_CNTR_MAX			0x14

#define RUN_MODE_MASK			GENMASK(4, 4)
#define RUN_MODE_SHIFT			4
#define GPT_EN_MASK			GENMASK(0, 0)
#define GPT_EN_SHIFT			0

#define CNTR_MAX_IRQ_EN_MASK		GENMASK(0, 0)
#define CNTR_MAX_IRQ_EN_SHIFT		0

struct aic_timer {
	void __iomem *base;
	struct clk *clk;
	struct reset_control *reset;
	u32 freq;
	int irq;
};

struct aic_clkevt {
	struct clock_event_device ce;
	struct aic_timer timer;
};

struct aic_clksrc {
	struct clocksource cs;
	struct aic_timer timer;
};

static struct aic_clkevt *aic_clkevt;
static struct aic_clksrc *aic_clksrc;

static inline struct aic_timer *to_aic_timer(struct clock_event_device *ce)
{
	return &container_of(ce, struct aic_clkevt, ce)->timer;
}

static void aic_timer_clk_div_set(struct aic_timer *timer, u32 div)
{
	writel(div, (timer->base + GPT_CLK));
}

static void aic_timer_en(struct aic_timer *timer, u32 enable)
{
	writel_bits(enable, GPT_EN_MASK, GPT_EN_SHIFT, (timer->base + GPT_CTL));
}

static void aic_timer_setup(struct aic_timer *timer, u32 cnt, u32 period)
{
	writel(cnt, (timer->base + GPT_CNTR_MAX));
	writel_bits(period, RUN_MODE_MASK, RUN_MODE_SHIFT, (timer->base + GPT_CTL));
}

static int aic_timer_shutdown(struct clock_event_device *ce)
{
	struct aic_timer *timer = to_aic_timer(ce);

	aic_timer_en(timer, 0);

	return 0;
}

static int aic_timer_set_oneshot(struct clock_event_device *ce)
{
	struct aic_timer *timer = to_aic_timer(ce);

	aic_timer_en(timer, 0);
	aic_timer_setup(timer, timer->freq / HZ, 0);
	aic_timer_en(timer, 1);

	return 0;
}

static int aic_timer_set_periodic(struct clock_event_device *ce)
{
	struct aic_timer *timer = to_aic_timer(ce);

	aic_timer_en(timer, 0);
	aic_timer_setup(timer, timer->freq / HZ, 1);
	aic_timer_en(timer, 1);

	return 0;
}

static int aic_timer_set_next_event(unsigned long evt, struct clock_event_device *ce)
{
	struct aic_timer *timer = to_aic_timer(ce);

	aic_timer_en(timer, 0);
	aic_timer_setup(timer, evt, 0);
	aic_timer_en(timer, 1);

	return 0;
}

static irqreturn_t aic_timer_interrupt(int irq, void *dev_id)
{
	struct clock_event_device *ce = dev_id;
	struct aic_timer *timer = to_aic_timer(ce);

	writel(0x1, timer->base + GPT_IRQ_STA);

	if (clockevent_state_oneshot(ce))
		aic_timer_en(timer, 0);

	ce->event_handler(ce);

	return IRQ_HANDLED;
}

static int __init aic_timer_probe(struct aic_timer *timer, struct device_node *np)
{
	int ret = -EINVAL;
	u32 div;

	timer->base = of_iomap(np, 0);
	if (!timer->base) {
		pr_err("Failed to get base address for '%s'\n", AIC_GPT_NAME);
		return -ENXIO;
	}

	if (of_device_is_compatible(np, "artinchip,aic-gpt"))
		pr_info("match the timer: '%s'\n", AIC_GPT_NAME);

	timer->clk = of_clk_get_by_name(np, "gpt");
	if (IS_ERR(timer->clk)) {
		ret = PTR_ERR(timer->clk);
		pr_err("Failed to get clk for '%s'\n", AIC_GPT_NAME);
		goto out_unmap;
	}

	ret = clk_prepare_enable(timer->clk);
	if (ret) {
		pr_err("Failed to enable clk for '%s'\n", AIC_GPT_NAME);
		goto out_unmap;
	}

	timer->freq = clk_get_rate(timer->clk);

	div = timer->freq / GPTIMER_DEFAULT_CYCLE;
	timer->freq = timer->freq / div;

	/*
	 * GPT module with one reset shared by all channels.
	 */
	timer->reset = of_reset_control_get_shared(np, NULL);
	if (IS_ERR(timer->reset)) {
		ret = PTR_ERR(timer->reset);
		pr_err("Failed to get reset for '%s'\n", AIC_GPT_NAME);
		goto out_reset;
	}
	reset_control_deassert(timer->reset);

	/* IRQ is optional: only the clockevent channel needs one */
	timer->irq = irq_of_parse_and_map(np, 0);

	/* set the gpt clock div */
	aic_timer_clk_div_set(timer, (div - 1));

	return 0;

out_reset:
	clk_disable_unprepare(timer->clk);
out_unmap:
	iounmap(timer->base);

	return ret;
}

static void __init aic_timer_cleanup(struct aic_timer *timer)
{
	clk_disable_unprepare(timer->clk);
	reset_control_assert(timer->reset);
	iounmap(timer->base);
}

static void aic_timer_suspend(struct clock_event_device *ce)
{
	struct aic_clkevt *clkevt = container_of(ce, struct aic_clkevt, ce);

	reset_control_deassert(clkevt->timer.reset);
	clk_disable_unprepare(clkevt->timer.clk);
}

static void aic_timer_resume(struct clock_event_device *ce)
{
	struct aic_clkevt *clkevt = container_of(ce, struct aic_clkevt, ce);

	clk_prepare_enable(clkevt->timer.clk);
	reset_control_deassert(clkevt->timer.reset);

	/* set the gpt clock div */
	aic_timer_clk_div_set(&clkevt->timer, (clk_get_rate(clkevt->timer.clk) / GPTIMER_DEFAULT_CYCLE - 1));

	writel_bits(1, CNTR_MAX_IRQ_EN_MASK, CNTR_MAX_IRQ_EN_SHIFT, (aic_clkevt->timer.base + GPT_IRQ_EN));
}

static int __init aic_clkevt_init(struct device_node *np)
{
	struct clock_event_device *ce;
	int ret = -EINVAL;

	aic_clkevt = kzalloc(sizeof(struct aic_clkevt), GFP_KERNEL);
	if (!aic_clkevt) {
		ret = -ENOMEM;
		goto out;
	}

	ret = aic_timer_probe(&aic_clkevt->timer, np);
	if (ret)
		goto out_probe;

	if (!aic_clkevt->timer.irq) {
		pr_err("No IRQ for clockevent '%s'\n", AIC_GPT_NAME);
		ret = -EINVAL;
		goto out_irq;
	}

	ce = &aic_clkevt->ce;
	ce->name = AIC_GPT_NAME;
	ce->features = CLOCK_EVT_FEAT_PERIODIC | CLOCK_EVT_FEAT_ONESHOT;
	ce->set_next_event = aic_timer_set_next_event;
	ce->set_state_shutdown = aic_timer_shutdown;
	ce->set_state_periodic = aic_timer_set_periodic;
	ce->set_state_oneshot = aic_timer_set_oneshot;
	ce->irq = aic_clkevt->timer.irq;
	ce->cpumask = cpumask_of(0);
	ce->rating = 350;
	ce->suspend = aic_timer_suspend;
	ce->resume = aic_timer_resume;

	writel_bits(1, CNTR_MAX_IRQ_EN_MASK, CNTR_MAX_IRQ_EN_SHIFT, (aic_clkevt->timer.base + GPT_IRQ_EN));

	ret = request_irq(aic_clkevt->timer.irq, aic_timer_interrupt, IRQF_TIMER,
			  AIC_GPT_NAME, ce);
	if (ret) {
		pr_err("Failed to initialize '%s': %d\n",
			AIC_GPT_NAME, ret);
		goto out_irq;
	}

	clockevents_config_and_register(&aic_clkevt->ce, aic_clkevt->timer.freq, 1, UINT_MAX);
	return 0;

out_irq:
	aic_timer_cleanup(&aic_clkevt->timer);
out_probe:
	kfree(aic_clkevt);
out:
	/* Leave aic_clkevt not NULL to prevent future init */
	aic_clkevt = ERR_PTR(ret);
	return ret;
}

static u64 aic_gpt_cs_read(struct clocksource *cs)
{
	struct aic_clksrc *clksrc = container_of(cs, struct aic_clksrc, cs);

	return readl(clksrc->timer.base + GPT_CNTR);
}

static int __init aic_clksrc_init(struct device_node *np)
{
	struct clocksource *cs;
	int ret = -EINVAL;

	aic_clksrc = kzalloc(sizeof(struct aic_clksrc), GFP_KERNEL);
	if (!aic_clksrc)
		return -ENOMEM;

	ret = aic_timer_probe(&aic_clksrc->timer, np);
	if (ret)
		goto out_probe;

	/*
	 * Run as a free-running 32-bit counter: maximum reload value in
	 * periodic mode, interrupt disabled. The counter wraps around
	 * every 2^32 ticks (4295s at 1MHz), which the clocksource core
	 * handles via the mask.
	 */
	aic_timer_en(&aic_clksrc->timer, 0);
	aic_timer_setup(&aic_clksrc->timer, UINT_MAX, 1);
	aic_timer_en(&aic_clksrc->timer, 1);

	cs = &aic_clksrc->cs;
	cs->name = "aic_gpt_clocksource";
	cs->rating = 450;	/* win over riscv_clocksource (400) */
	cs->mask = CLOCKSOURCE_MASK(32);
	cs->flags = CLOCK_SOURCE_IS_CONTINUOUS;
	cs->read = aic_gpt_cs_read;

	clocksource_register_hz(cs, aic_clksrc->timer.freq);

	return 0;

out_probe:
	kfree(aic_clksrc);
	/* Leave it non-NULL to prevent future init attempts */
	aic_clksrc = ERR_PTR(ret);
	return ret;
}

static int __init aic_timer_init(struct device_node *np)
{
	/*
	 * The first matching node (gpt0) drives the clockevent device,
	 * the second one (gpt1) drives the clocksource. Keep the DTS
	 * order: gpt0 before gpt1.
	 */
	if (!aic_clkevt)
		return aic_clkevt_init(np);

	if (!aic_clksrc)
		return aic_clksrc_init(np);

	pr_err("Too many timer definitions for '%s'\n", AIC_GPT_NAME);
	return -EINVAL;
}

TIMER_OF_DECLARE(aic_timer, "artinchip,aic-gpt", aic_timer_init);



