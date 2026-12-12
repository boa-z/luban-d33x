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
#include <linux/spinlock.h>
#include "clk-aic.h"

struct clk_fixed_parent_mod {
	struct clk_hw hw;
	void __iomem *reg;
	const char *name;
	s8 *table_gates;
	u8 num_gates;
	u8 div_bit;
	u8 div_mask;
	u32 saved_reg_val;
};
#define to_clk_fixed_parent_mod(_hw)                                           \
	container_of(_hw, struct clk_fixed_parent_mod, hw)

static int clk_fixed_parent_mod_prepare(struct clk_hw *hw)
{
	struct clk_fixed_parent_mod *mod = to_clk_fixed_parent_mod(hw);
	u32 i, val;

	if (!mod->table_gates)
		return -EINVAL;

	if (mod->table_gates[0] < 0)
		return 0;

	if (!mod->reg)
		return 0;

	val = readl(mod->reg);

	for (i = 0; i < mod->num_gates; i++) {
		val |= (1 << mod->table_gates[i]);
		writel(val, mod->reg);
	}

	return 0;
}

static void clk_fixed_parent_mod_unprepare(struct clk_hw *hw)
{
	struct clk_fixed_parent_mod *mod = to_clk_fixed_parent_mod(hw);
	u32 val;
	s32 i;

	if (!mod->table_gates)
		return;

	if (mod->table_gates[0] < 0)
		return;

	if (!mod->reg || !mod->num_gates)
		return;

	val = readl(mod->reg);

	for (i = mod->num_gates - 1; i >= 0; i--) {
		val &= ~(1 << mod->table_gates[i]);
		writel(val, mod->reg);
	}
}

static int clk_fixed_parent_mod_is_prepared(struct clk_hw *hw)
{
	struct clk_fixed_parent_mod *mod = to_clk_fixed_parent_mod(hw);
	u32 val, i, ret = 1;

	if (!mod->table_gates)
		return -EINVAL;

	if (mod->table_gates[0] < 0)
		return ret;

	if (!mod->reg)
		return 0;

	val = readl(mod->reg);

	for (i = 0;  i < mod->num_gates; i++) {
		ret &= ((val & (1 << mod->table_gates[i])) >> mod->table_gates[i]);
		if (!ret)
			return ret;
	}

	return ret;
}

static unsigned long clk_fixed_parent_mod_recalc_rate(struct clk_hw *hw,
						      unsigned long parent_rate)
{
	struct clk_fixed_parent_mod *mod = to_clk_fixed_parent_mod(hw);
	unsigned long rate, div;

	if (!mod->div_mask || !mod->reg)
		return parent_rate;

	div = (readl(mod->reg) >> mod->div_bit) & mod->div_mask;
	rate = parent_rate / (div + 1);
	return rate;
}

static long clk_fixed_parent_mod_round_rate(struct clk_hw *hw,
					    unsigned long rate,
					    unsigned long *prate)
{
	struct clk_fixed_parent_mod *mod = to_clk_fixed_parent_mod(hw);
	unsigned long rrate, parent_rate, div, max_div;

	parent_rate = *prate;
	if (!rate || !mod->div_mask)
		return parent_rate;

	max_div = mod->div_mask + 1;
	div = DIV_ROUND_CLOSEST(parent_rate, rate);
	/* Keep the divider inside the register field */
	if (!div)
		div = 1;
	else if (div > max_div)
		div = max_div;

	rrate = parent_rate / div;
	return rrate;
}

static u8 clk_fixed_parent_mod_get_parent(struct clk_hw *hw)
{
	return 0;
}

static int clk_fixed_parent_mod_set_rate(struct clk_hw *hw, unsigned long rate,
					 unsigned long parent_rate)
{
	struct clk_fixed_parent_mod *mod = to_clk_fixed_parent_mod(hw);
	u32 val, div, max_div;

	if (!mod->div_mask || !rate)
		return 0;

	max_div = mod->div_mask + 1;
	div = DIV_ROUND_CLOSEST(parent_rate, rate);
	/* Keep the divider inside the register field */
	if (!div)
		div = 1;
	else if (div > max_div)
		div = max_div;

	if (!mod->reg)
		return 0;

	val = readl(mod->reg);
	val &= ~(mod->div_mask << mod->div_bit);
	val |= ((div - 1) << mod->div_bit);
	writel(val, mod->reg);

	return 0;
}

static int clk_fixed_parent_mod_save_context(struct clk_hw *hw)
{
	struct clk_fixed_parent_mod *mod = to_clk_fixed_parent_mod(hw);

	if (!mod->reg)
		return 0;

	mod->saved_reg_val = readl(mod->reg);
	return 0;
}

static void clk_fixed_parent_mod_restore_context(struct clk_hw *hw)
{
	struct clk_fixed_parent_mod *mod = to_clk_fixed_parent_mod(hw);

	if (!mod->reg)
		return;

	if (clk_fixed_parent_mod_is_prepared(hw))
		return;

	writel(mod->saved_reg_val, mod->reg);
}

static const struct clk_ops clk_fixed_parent_mod_ops = {
	.prepare	= clk_fixed_parent_mod_prepare,
	.unprepare	= clk_fixed_parent_mod_unprepare,
	.is_prepared	= clk_fixed_parent_mod_is_prepared,
	.recalc_rate	= clk_fixed_parent_mod_recalc_rate,
	.round_rate	= clk_fixed_parent_mod_round_rate,
	.get_parent	= clk_fixed_parent_mod_get_parent,
	.set_rate	= clk_fixed_parent_mod_set_rate,
	.save_context	= clk_fixed_parent_mod_save_context,
	.restore_context = clk_fixed_parent_mod_restore_context,
};

struct clk_hw *aic_clk_hw_fixed_parent(void __iomem *base,
				       const struct fixed_parent_clk_cfg *cfg)
{
	struct clk_fixed_parent_mod *mod;
	struct clk_init_data init = { };
	struct clk_hw *hw;
	int ret;

	if (cfg->type == AIC_FPCLK_FIXED_FACTOR) {
		hw = aic_clk_hw_fixed_factor(cfg->name, cfg->parent_names[0],
					     cfg->fact_mult, cfg->fact_div);
		return hw;
	}

	/* Otherwise AIC_FPCLK_NORMAL */
	mod = kzalloc(sizeof(*mod), GFP_KERNEL);
	if (!mod)
		return ERR_PTR(-ENOMEM);

	if (cfg->offset_reg == CLK_NULL_REG)
		mod->reg = NULL;
	else
		mod->reg = base + cfg->offset_reg;
	mod->table_gates = cfg->table_gates;
	mod->num_gates = cfg->num_gates;
	mod->div_bit = cfg->div_bit;
	mod->div_mask = (1 << cfg->div_width) - 1;
	mod->name = cfg->name;

	init.name = cfg->name;
	init.ops = &clk_fixed_parent_mod_ops;
	init.flags = CLK_GET_RATE_NOCACHE | cfg->flags;
	init.parent_names = cfg->parent_names;
	init.num_parents = cfg->num_parents;

	mod->hw.init = &init;
	hw = &mod->hw;

	ret = clk_hw_register(NULL, hw);
	if (ret) {
		kfree(mod);
		return ERR_PTR(ret);
	}

	return hw;
}
