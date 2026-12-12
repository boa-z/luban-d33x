// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2023-2025, ArtInChip Technology Co., Ltd
 */
#include <linux/clk.h>
#include <linux/clk-provider.h>
#include <linux/err.h>
#include <linux/io.h>
#include <linux/of.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/delay.h>
#include <linux/minmax.h>
#include "clk-aic.h"

struct clk_auth_mod {
	struct clk_hw hw;
	const char *name;
	void __iomem *reg;
	void __iomem *wr_auth_reg;
	u32 offset_reg;
	u32 key_code;
	u8 key_bit;
	u8 key_mask;
	u8 wr_auth_bit;
	s8 *table_gates;
	u8 num_gates;
	s8 mux_bit;
	u8 mux_mask;
	struct multi_parent_div *table_div;
	u8 num_div;
	const struct mux2_sel *mux2;
	void __iomem *sub_mux_reg;
	s8 sub_mux_bit;
	u8 num_mux2;
	u32 saved_reg_val;
};

#define to_clk_auth_mod(_hw)                     \
	container_of(_hw, struct clk_auth_mod, hw)

static int clk_auth_mod_write(struct clk_auth_mod *mod, u32 val)
{
	u32 reg_val;

	if (!mod->wr_auth_reg) {
		if (mod->key_bit < 0)
			return -EINVAL;
		val &= ~(mod->key_mask << mod->key_bit);
		val |= mod->key_code << mod->key_bit;
	} else {
		reg_val = (mod->key_code << mod->key_bit) | mod->offset_reg;
		writel(reg_val, mod->wr_auth_reg);
		udelay(100);
		reg_val = readl(mod->wr_auth_reg);
		if (!(reg_val & (1 << mod->wr_auth_bit))) {
			pr_err("module request CMU write authorize failed\n");
			return -EIO;
		}
	}

	writel(val, mod->reg);

	return 0;
}

static int clk_auth_mod_prepare(struct clk_hw *hw)
{
	struct clk_auth_mod *mod = to_clk_auth_mod(hw);
	u32 i, val;
	s32 ret;

	if (!mod->table_gates)
		return -EINVAL;

	if (mod->table_gates[0] < 0)
		return 0;

	val = readl(mod->reg);

	for (i = 0; i < mod->num_gates; i++) {
		val |= (1 << mod->table_gates[i]);
		ret = clk_auth_mod_write(mod, val);
		if (ret)
			return ret;
	}

	return 0;
}

static void clk_auth_mod_unprepare(struct clk_hw *hw)
{
	struct clk_auth_mod *mod = to_clk_auth_mod(hw);
	u32 val;
	s32 i, ret;

	if (!mod->table_gates)
		return;

	if (mod->table_gates[0] < 0)
		return;

	if (!mod->num_gates)
		return;

	val = readl(mod->reg);

	for (i = mod->num_gates - 1; i >= 0; i--) {
		val &= ~(1 << mod->table_gates[i]);
		ret = clk_auth_mod_write(mod, val);
		if (ret) {
			pr_err("module unprepare clock failed\n");
			return;
		}
	}
}

static int clk_auth_mod_is_prepared(struct clk_hw *hw)
{
	struct clk_auth_mod *mod = to_clk_auth_mod(hw);
	u32 val, i, ret = 1;

	if (!mod->table_gates)
		return -EINVAL;

	if (mod->table_gates[0] < 0)
		return ret;

	val = readl(mod->reg);

	for (i = 0;  i < mod->num_gates; i++) {
		ret &= ((val & (1 << mod->table_gates[i])) >> mod->table_gates[i]);
		if (!ret)
			return ret;
	}

	return ret;
}

static unsigned long clk_auth_mod_recalc_rate(struct clk_hw *hw,
					      unsigned long parent_rate)
{
	unsigned long rate, div = 0, div_mask, parent_index = 0;
	struct clk_auth_mod *mod = to_clk_auth_mod(hw);

	parent_index = (readl(mod->reg) >> mod->mux_bit) & mod->mux_mask;

	if (!mod->table_div || parent_index >= mod->num_div)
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

static void try_best_divider(u32 rate, u32 parent_rate,
				u32 max_div, u32 *div)
{
	u32 i, min_delta = U32_MAX, best_div = 1;

	if (!rate) {
		*div = 1;
		return;
	}

	/*
	 * Divide-form search: pick the divider whose output
	 * (parent_rate / i) is closest to the request. The old multiplier
	 * form (i * rate) overflowed u32 for rates beyond ~68 MHz and
	 * bailed out early with the floor divider i - 1 as soon as
	 * i * rate passed parent_rate, skipping an exact divider that
	 * landed a few Hz short of the parent rate.
	 */
	for (i = 1; i <= max_div; i++) {
		u32 out = parent_rate / i;
		u32 delta = out > rate ? out - rate : rate - out;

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

static u8 clk_auth_mod_get_parent(struct clk_hw *hw)
{
	struct clk_auth_mod *mod = to_clk_auth_mod(hw);
	u32 sel, sub;
	u8 i;

	sel = (readl(mod->reg) >> mod->mux_bit) & mod->mux_mask;

	if (!mod->mux2) {
		/* A reserved mux value would leave this clock without a parent */
		if (sel >= clk_hw_get_num_parents(hw)) {
			pr_warn_once("%s: reserved mux %u\n", mod->name, sel);
			return 0;
		}
		return sel;
	}

	sub = (readl(mod->sub_mux_reg) >> mod->sub_mux_bit) & 1;

	for (i = 0; i < mod->num_mux2; i++) {
		if (mod->mux2[i].sel != sel)
			continue;
		if (mod->mux2[i].sub < 0 || mod->mux2[i].sub == sub)
			return i;
	}

	pr_warn_once("%s: unknown mux %u/%u\n", mod->name, sel, sub);
	return 0;
}

/*
 * The second-level source is not a glitchless switch: park on SEL=0,
 * change it, then select the target.
 */
static int clk_auth_mod_set_parent_mux2(struct clk_hw *hw, u8 index)
{
	struct clk_auth_mod *mod = to_clk_auth_mod(hw);
	const struct mux2_sel *pm;
	u32 val, cur;
	int ret;

	if (index >= mod->num_mux2)
		return -EINVAL;

	pm = &mod->mux2[index];

	if (pm->sub >= 0) {
		cur = (readl(mod->sub_mux_reg) >> mod->sub_mux_bit) & 1;
		if (cur != pm->sub) {
			val = readl(mod->reg);
			val &= ~(mod->mux_mask << mod->mux_bit);
			ret = clk_auth_mod_write(mod, val);
			if (ret)
				return ret;

			/* Not write-protected, no auth key needed */
			val = readl(mod->sub_mux_reg);
			val &= ~(1 << mod->sub_mux_bit);
			val |= (u32)pm->sub << mod->sub_mux_bit;
			writel(val, mod->sub_mux_reg);
		}
	}

	val = readl(mod->reg);
	val &= ~(mod->mux_mask << mod->mux_bit);
	val |= (u32)pm->sel << mod->mux_bit;

	return clk_auth_mod_write(mod, val);
}

static int clk_auth_mod_set_parent(struct clk_hw *hw, u8 index)
{
	struct clk_auth_mod *mod = to_clk_auth_mod(hw);
	u32 val, ret;

	if (mod->mux2)
		return clk_auth_mod_set_parent_mux2(hw, index);

	val = readl(mod->reg);
	val &= ~(mod->mux_mask << mod->mux_bit);
	val |= index << mod->mux_bit;

	ret = clk_auth_mod_write(mod, val);
	if (ret)
		return ret;

	return 0;
}

static int clk_auth_mod_set_rate(struct clk_hw *hw, unsigned long rate,
				 unsigned long parent_rate)
{
	struct clk_auth_mod *mod = to_clk_auth_mod(hw);
	u32 val, div, div_mask, parent_index;
	s32 ret;

	val = readl(mod->reg);
	parent_index = (readl(mod->reg) >> mod->mux_bit) & mod->mux_mask;

	if (!mod->table_div || parent_index >= mod->num_div ||
	    mod->table_div[parent_index].shift < 0)
		return -ENOTSUPP;

	div_mask = (1 << mod->table_div[parent_index].wd.width) - 1;
	try_best_divider(rate, parent_rate, div_mask + 1, &div);

	val &= ~(div_mask << mod->table_div[parent_index].shift);
	val |= ((div - 1) << mod->table_div[parent_index].shift);
	ret = clk_auth_mod_write(mod, val);
	if (ret)
		return ret;

	return 0;
}

static int clk_auth_mod_determine_rate(struct clk_hw *hw,
				       struct clk_rate_request *req)
{
	struct clk_auth_mod *mod = to_clk_auth_mod(hw);
	int parent_index;
	uint32_t best_parent_rate;
	struct clk_hw *parent;

	/* Prefer the 24M parent only for an exact 24MHz request; use the
	 * PLL parent otherwise. Clamp to the last valid parent so that
	 * single-parent clocks (cpu0/cpu1) stay safe.
	 */
	if (mod->mux2)
		/* Which PLL the CPU runs from is a board decision, not
		 * something to derive from a rate request. */
		parent_index = clk_auth_mod_get_parent(hw);
	else if (req->rate == 24000000)
		parent_index = 0;
	else
		parent_index = min(1, clk_hw_get_num_parents(hw) - 1);

	parent = clk_hw_get_parent_by_index(hw, parent_index);
	if (!parent)
		return -EINVAL;
	req->best_parent_hw = parent;
	best_parent_rate = clk_hw_get_rate(parent);

	req->best_parent_rate = best_parent_rate;

	return 0;
}

static int clk_auth_mod_save_context(struct clk_hw *hw)
{
	struct clk_auth_mod *mod = to_clk_auth_mod(hw);

	mod->saved_reg_val = readl(mod->reg);
	return 0;
}

static void clk_auth_mod_restore_context(struct clk_hw *hw)
{
	struct clk_auth_mod *mod = to_clk_auth_mod(hw);

	clk_auth_mod_write(mod, mod->saved_reg_val);
}


static const struct clk_ops clk_auth_mod_ops = {
	.prepare	= clk_auth_mod_prepare,
	.unprepare	= clk_auth_mod_unprepare,
	.is_prepared	= clk_auth_mod_is_prepared,
	.recalc_rate	= clk_auth_mod_recalc_rate,
	.determine_rate = clk_auth_mod_determine_rate,
	.get_parent	= clk_auth_mod_get_parent,
	.set_parent	= clk_auth_mod_set_parent,
	.set_rate	= clk_auth_mod_set_rate,
	.save_context	= clk_auth_mod_save_context,
	.restore_context = clk_auth_mod_restore_context,
};

struct clk_hw *aic_clk_hw_auth(void __iomem *base,
			       const struct auth_clk_cfg *cfg)
{
	struct clk_auth_mod *mod;
	struct clk_hw *hw;
	struct clk_init_data init = { };
	int ret;

	mod = kzalloc(sizeof(*mod), GFP_KERNEL);
	if (!mod)
		return ERR_PTR(-ENOMEM);

	mod->reg = base + cfg->offset_reg;
	if (cfg->offset_wr_auth_reg == CLK_NULL_REG)
		mod->wr_auth_reg = NULL;
	else
		mod->wr_auth_reg = base + cfg->offset_wr_auth_reg;
	mod->offset_reg = cfg->offset_reg;
	mod->key_code = cfg->key_code;
	mod->key_bit = cfg->key_bit;
	mod->key_mask = (1 << cfg->key_width) - 1;
	mod->wr_auth_bit = cfg->wr_auth_bit;
	mod->table_gates = cfg->table_gates;
	mod->num_gates = cfg->num_gates;
	mod->mux_bit = cfg->mux_bit;
	mod->mux_mask = (1 << cfg->mux_width) - 1;
	mod->table_div = cfg->table_div;
	mod->num_div = cfg->num_div;
	mod->name = cfg->name;
	if (cfg->mux2) {
		mod->mux2 = cfg->mux2;
		mod->num_mux2 = cfg->num_mux2;
		mod->sub_mux_bit = cfg->sub_mux_bit;
		mod->sub_mux_reg = base + cfg->offset_sub_reg;
	}

	init.name = cfg->name;
	init.ops = &clk_auth_mod_ops;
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
