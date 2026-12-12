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

struct clk_multi_parent_mod {
	struct clk_hw hw;
	void __iomem *reg;
	const char *name;
	s8 *table_gates;
	u8 num_gates;
	u8 mux_bit;
	u8 mux_mask;
	struct multi_parent_div *table_div;
	u8 num_div;
	u32 saved_reg_val;
};

#define to_clk_multi_parent_mod(_hw)                                           \
	container_of(_hw, struct clk_multi_parent_mod, hw)

static int clk_multi_parent_mod_prepare(struct clk_hw *hw)
{
	struct clk_multi_parent_mod *mod = to_clk_multi_parent_mod(hw);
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

static void clk_multi_parent_mod_unprepare(struct clk_hw *hw)
{
	struct clk_multi_parent_mod *mod = to_clk_multi_parent_mod(hw);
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

	writel(val, mod->reg);
}

static int clk_multi_parent_mod_is_prepared(struct clk_hw *hw)
{
	struct clk_multi_parent_mod *mod = to_clk_multi_parent_mod(hw);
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

static unsigned long clk_multi_parent_mod_recalc_rate(struct clk_hw *hw,
							unsigned long parent_rate)
{
	unsigned long rate, div = 0, div_mask, parent_index = 0;
	struct clk_multi_parent_mod *mod = to_clk_multi_parent_mod(hw);

	if (!mod->table_div || !mod->reg)
		return parent_rate;

	parent_index = (readl(mod->reg) >> mod->mux_bit) & mod->mux_mask;

	if (parent_index >= mod->num_div)
		return parent_rate;

	if (mod->table_div[parent_index].shift < 0) {
		rate = parent_rate / mod->table_div[parent_index].wd.div;
	} else {
		div_mask = (1 << mod->table_div[parent_index].wd.width) - 1;
		div = (readl(mod->reg) >> mod->table_div[parent_index].shift) & div_mask;
		rate = parent_rate / (div + 1);
	}

	return rate;
}

static unsigned long abs_ul(unsigned long a, unsigned long b)
{
	return a > b ? a - b : b - a;
}

static void try_best_divider(u32 rate, u32 parent_rate,
				u32 max_div, u32 *div)
{
	u32 i, min_delta = U32_MAX, best_div = 1;

	if (!rate) {
		*div = 1;
		return;
	}

	for (i = 1; i <= max_div; i++) {
		u32 delta = abs_ul(parent_rate / i, rate);

		if (!delta) {
			*div = i;
			return;
		}
		if (delta < min_delta) {
			min_delta = delta;
			best_div = i;
		}
	}

	*div = best_div;
}

static int clk_multi_parent_best(struct clk_hw *hw, unsigned long rate,
				 u8 *best_idx, unsigned long *best_prate,
				 unsigned long *best_rate, u32 *best_div)
{
	struct clk_multi_parent_mod *mod = to_clk_multi_parent_mod(hw);
	u32 num_parents = clk_hw_get_num_parents(hw);
	u32 parent_index, div = 1, div_mask;
	unsigned long min_delta = ULONG_MAX;
	int best = -1;

	if (!mod->table_div)
		return -EINVAL;

	for (parent_index = 0; parent_index < num_parents; parent_index++) {
		struct clk_hw *phw;
		unsigned long prate, got, delta;
		bool integer;

		if (parent_index >= mod->num_div)
			break;

		phw = clk_hw_get_parent_by_index(hw, parent_index);
		if (!phw)
			continue;

		prate = clk_hw_get_rate(phw);
		integer = mod->table_div[parent_index].shift >= 0;
		if (integer) {
			div_mask = (1 << mod->table_div[parent_index].wd.width) - 1;
			try_best_divider(rate, prate, div_mask + 1, &div);
			got = div ? prate / div : 0;
		} else {
			div = mod->table_div[parent_index].wd.div;
			if (!div)
				div = 1;
			got = prate / div;
		}

		delta = abs_ul(got, rate);
		if (best < 0 || delta < min_delta ||
		    (delta == min_delta && integer &&
		     mod->table_div[best].shift < 0)) {
			min_delta = delta;
			best = parent_index;
			*best_idx = parent_index;
			*best_prate = prate;
			*best_rate = got;
			if (best_div)
				*best_div = div;
			if (!delta && integer)
				break;
		}
	}

	return best < 0 ? -EINVAL : 0;
}

static u8 clk_multi_parent_mod_get_parent(struct clk_hw *hw)
{
	struct clk_multi_parent_mod *mod = to_clk_multi_parent_mod(hw);

	if (!mod->reg)
		return 0;

	return (readl(mod->reg) >> mod->mux_bit) & mod->mux_mask;
}

static int clk_multi_parent_mod_set_parent(struct clk_hw *hw, u8 index)
{
	struct clk_multi_parent_mod *mod = to_clk_multi_parent_mod(hw);
	u32 val;

	if (!mod->reg)
		return 0;

	val = readl(mod->reg);
	val &= ~(mod->mux_mask << mod->mux_bit);
	val |= index << mod->mux_bit;
	writel(val, mod->reg);

	return 0;
}

static int clk_multi_parent_mod_set_rate(struct clk_hw *hw, unsigned long rate,
					 unsigned long parent_rate)
{
	struct clk_multi_parent_mod *mod = to_clk_multi_parent_mod(hw);
	u32 val, div = 1, div_mask;
	unsigned long best_prate, best_rate;
	u8 idx;
	int ret;

	if (!mod->reg)
		return 0;

	(void)parent_rate;

	ret = clk_multi_parent_best(hw, rate, &idx, &best_prate, &best_rate,
				    &div);
	if (ret)
		return ret;

	(void)best_rate;

	val = readl(mod->reg);
	val &= ~(mod->mux_mask << mod->mux_bit);
	val |= idx << mod->mux_bit;

	if (mod->table_div[idx].shift >= 0) {
		div_mask = (1 << mod->table_div[idx].wd.width) - 1;
		if (!div)
			div = 1;
		val &= ~(div_mask << mod->table_div[idx].shift);
		val |= ((div - 1) << mod->table_div[idx].shift);
	}

	writel(val, mod->reg);

	return 0;
}

static int clk_multi_parent_mod_determine_rate(struct clk_hw *hw,
					  struct clk_rate_request *req)
{
	unsigned long best_prate, best_rate;
	u32 div;
	u8 idx;
	int ret;

	ret = clk_multi_parent_best(hw, req->rate, &idx, &best_prate,
				    &best_rate, &div);
	if (ret)
		return ret;

	req->best_parent_hw = clk_hw_get_parent_by_index(hw, idx);
	req->best_parent_rate = best_prate;
	req->rate = best_rate;

	return 0;
}

static int clk_multi_parent_mod_save_context(struct clk_hw *hw)
{
	struct clk_multi_parent_mod *mod = to_clk_multi_parent_mod(hw);

	if (!mod->reg)
		return 0;

	mod->saved_reg_val = readl(mod->reg);
	return 0;
}

static void clk_multi_parent_mod_restore_context(struct clk_hw *hw)
{
	struct clk_multi_parent_mod *mod = to_clk_multi_parent_mod(hw);

	if (!mod->reg)
		return;

	writel(mod->saved_reg_val, mod->reg);
}

static const struct clk_ops clk_multi_parent_mod_ops = {
	.prepare	= clk_multi_parent_mod_prepare,
	.unprepare	= clk_multi_parent_mod_unprepare,
	.is_prepared	= clk_multi_parent_mod_is_prepared,
	.recalc_rate	= clk_multi_parent_mod_recalc_rate,
	.determine_rate = clk_multi_parent_mod_determine_rate,
	.get_parent	= clk_multi_parent_mod_get_parent,
	.set_parent	= clk_multi_parent_mod_set_parent,
	.set_rate	= clk_multi_parent_mod_set_rate,
	.save_context	= clk_multi_parent_mod_save_context,
	.restore_context = clk_multi_parent_mod_restore_context,
};


struct clk_hw *aic_clk_hw_multi_parent(void __iomem *base,
					   const struct multi_parent_clk_cfg *cfg)
{
	struct clk_multi_parent_mod *mod;
	struct clk_hw *hw;
	struct clk_init_data init = { };
	int ret;

	mod = kzalloc(sizeof(*mod), GFP_KERNEL);
	if (!mod)
		return ERR_PTR(-ENOMEM);

	if (cfg->offset_reg == CLK_NULL_REG)
		mod->reg = NULL;
	else
		mod->reg = base + cfg->offset_reg;
	mod->table_gates = cfg->table_gates;
	mod->num_gates = cfg->num_gates;
	mod->mux_bit = cfg->mux_bit;
	mod->mux_mask = (1 << cfg->mux_width) - 1;
	mod->table_div = cfg->table_div;
	mod->num_div = cfg->num_div;
	mod->name = cfg->name;

	init.name = cfg->name;
	init.ops = &clk_multi_parent_mod_ops;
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
