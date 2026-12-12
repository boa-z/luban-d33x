// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2021-2026, ArtInChip Technology Co., Ltd
 */
#include <linux/clk.h>
#include <linux/clk-provider.h>
#include <linux/err.h>
#include <linux/io.h>
#include <linux/of.h>
#include <linux/slab.h>
#include <linux/delay.h>
#include <linux/jiffies.h>
#include <linux/spinlock.h>
#include <linux/kernel.h>
#include <linux/delay.h>
#include "clk-aic.h"

#define DPLL_CFG1_REG_OFFSET            (0x4)
#define DPLL_STS_REG_OFFSET             (0xC)
#define DPLL_SUB_EN                     BIT(31)
#define DPLL_GATING                     BIT(28)
#define DPLL_ENABLE                     (0xF00000E0)
#define DPLL_CFG0_FACTOR_M_SHIFT        (16)
#define DPLL_CFG0_FACTOR_N_SHIFT        (0)
#define DPLL_FACTOR_N_DIV_MASK          (0x10000)

struct clk_dpll {
    struct clk_hw hw;
    const char *name;
    void __iomem *cfg0_reg;
};

#define to_clk_dpll(_hw)    container_of(_hw, struct clk_dpll, hw)

static int clk_dpll_wait_lock(struct clk_dpll *dpll)
{
	udelay(200);

	return 0;
}

static int clk_dpll_prepare(struct clk_hw *hw)
{
    struct clk_dpll *dpll = to_clk_dpll(hw);
    u32 val;

    val = readl(dpll->cfg0_reg + DPLL_CFG1_REG_OFFSET);
    pr_debug("%s: cfg0=0x%08x cfg1=0x%08x sts=0x%08x\n", dpll->name,
	     readl(dpll->cfg0_reg), val,
	     readl(dpll->cfg0_reg + DPLL_STS_REG_OFFSET));

    /*
     * U-Boot has already started the DPLL the CPU runs from; CFG1
     * must not be rewritten while the CPU fetches its clock from it.
     */
    if (!(val & (DPLL_SUB_EN | DPLL_GATING))) {
	pr_info("%s: not running, enabling\n", dpll->name);
	writel(DPLL_ENABLE, dpll->cfg0_reg + DPLL_CFG1_REG_OFFSET);
	clk_dpll_wait_lock(dpll);
    }

    return 0;
}

static void clk_dpll_unprepare(struct clk_hw *hw)
{
    struct clk_dpll *dpll = to_clk_dpll(hw);
    u32 reg_val;

    reg_val = readl(dpll->cfg0_reg);
    reg_val &= ~(1 << 28);
    writel(reg_val, dpll->cfg0_reg);

    writel(0x40000000, dpll->cfg0_reg + DPLL_CFG1_REG_OFFSET);
}

static long clk_dpll_round_rate(struct clk_hw *hw, unsigned long rate, unsigned long *prate)
{
	return rate;
}

static unsigned long clk_dpll_recalc_rate(struct clk_hw *hw, unsigned long parent_rate)
{
	struct clk_dpll *dpll = to_clk_dpll(hw);
	u32 factor_m, factor_n, reg_val;
	u64 rate, rate_int, rate_fra;

	reg_val = readl(dpll->cfg0_reg);
	factor_m = (reg_val >> DPLL_CFG0_FACTOR_M_SHIFT) & 0xff;
	factor_n = reg_val & 0xffff;

	rate_int = (u64)parent_rate * factor_m;
	rate_fra = (u64)parent_rate * factor_n / DPLL_FACTOR_N_DIV_MASK;
	rate = rate_int + rate_fra;

	return rate;
}


static int clk_dpll_set_rate(struct clk_hw *hw, unsigned long rate, unsigned long parent_rate)
{
	u32 factor_m, factor_n = 0, reg_val;
	unsigned long rate_fra;
	struct clk_dpll *dpll = to_clk_dpll(hw);

	factor_m = rate / parent_rate;
	rate_fra = rate % parent_rate;
	if (rate_fra)
		factor_n = (rate_fra * DPLL_FACTOR_N_DIV_MASK) / parent_rate;

	pr_debug("%s:  factor_m: %u, factor_n: %u\n", dpll->name, factor_m, factor_n);
	reg_val = (factor_m << DPLL_CFG0_FACTOR_M_SHIFT) | factor_n;
	writel(reg_val, dpll->cfg0_reg);

	return 0;
}

static const struct clk_ops clk_dpll_ops = {
	.prepare	= clk_dpll_prepare,
	.unprepare	= clk_dpll_unprepare,
	.set_rate	= clk_dpll_set_rate,
	.round_rate	= clk_dpll_round_rate,
	.recalc_rate	= clk_dpll_recalc_rate,
};

struct clk_hw *aic_clk_hw_dpll(void __iomem *base, const struct dpll_clk_cfg *cfg)
{
	struct clk_init_data init = { };
	struct clk_dpll *dpll;
	struct clk_hw *hw;
	int ret;

	dpll = kzalloc(sizeof(*dpll), GFP_KERNEL);
	if (!dpll)
		return ERR_PTR(-ENOMEM);

	dpll->cfg0_reg = base + cfg->offset_cfg0;
	dpll->name = cfg->name;

	init.name = cfg->name;
	init.ops = &clk_dpll_ops;
	init.flags = cfg->flags;
	init.parent_names = cfg->parent_names;
	init.num_parents = cfg->parent_names ? 1 : 0;

	dpll->hw.init = &init;
	hw = &dpll->hw;

	ret = clk_hw_register(NULL, hw);
	if (ret) {
		kfree(dpll);
		return ERR_PTR(ret);
	}

	return hw;
}
