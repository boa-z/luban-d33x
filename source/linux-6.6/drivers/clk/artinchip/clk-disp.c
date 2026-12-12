// SPDX-License-Identifier: GPL-2.0
/*
 * This file is used to control Display Subsystem clocks
 *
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

#define DISP_SCLK_CLK_PRE_EN		BIT(17)
#define DISP_SCLK_CLK_SRC_SEL		BIT(12)
#define DISP_SCLK_CLK_SRC_SEL_SHIFT	12

struct clk_disp_mod {
	struct clk_hw hw;
	void __iomem *reg;
	const char *name;
	u8 divn_bit;
	u8 divn_mask;
	u8 divm_bit;
	u8 divm_mask;
	u8 divl_bit;
	u8 divl_mask;
	s8 pix_divsel_bit;
	u8 pix_divsel_mask;
	u32 saved_reg_val;
};

#define to_clk_disp_mod(_hw) container_of(_hw, struct clk_disp_mod, hw)

static int clk_disp_mod_prepare(struct clk_hw *hw)
{
#ifdef CONFIG_CLK_ARTINCHIP_V3x
	struct clk_disp_mod *mod = to_clk_disp_mod(hw);
	u32 val;

	/*
	 * SCLK registers have CLK_PRE_EN (bit17) as the only clock gate.
	 * Enable it on prepare so that consumers which never call
	 * set_rate() still get a running pre-clock.
	 */
	if (mod->divn_mask) {
		val = readl(mod->reg);
		val |= DISP_SCLK_CLK_PRE_EN;
		writel(val, mod->reg);
	}
#endif
	return 0;
}

static unsigned long clk_disp_mod_recalc_rate(struct clk_hw *hw,
					unsigned long parent_rate)
{
	struct clk_disp_mod *mod = to_clk_disp_mod(hw);
	unsigned long rate, pix_divsel, divn, divm, divl;
	u32 reg_val;

	if (mod->divn_mask) {
		/* For sclk */
		divn = (readl(mod->reg) >> mod->divn_bit) & mod->divn_mask;
#ifdef CONFIG_CLK_ARTINCHIP_V2x
		rate = parent_rate / (1 << divn);
#else
		rate = parent_rate / (divn + 1);
#endif
	} else if (mod->divm_mask) {
		/* For pixclk */
		reg_val = readl(mod->reg);
		pix_divsel = (reg_val >> mod->pix_divsel_bit) &
				mod->pix_divsel_mask;
		switch (pix_divsel) {
		case 0:
			divl = (reg_val >> mod->divl_bit) & mod->divl_mask;
			divm = (reg_val >> mod->divm_bit) & mod->divm_mask;
			rate = parent_rate / (1 << divl) / (divm + 1);
			break;
		case 1:
			rate = parent_rate * 2 / 7;
			break;
		case 2:
			rate = parent_rate * 2 / 9;
			break;
		default:
			return -EINVAL;
		}
	} else
		return -EINVAL;

	return rate;

}

static void clk_disp_try_best_divider(struct clk_hw *hw, u32 rate,
			unsigned long *parent_rate, u32 max_divn, u32 *divn)
{
	struct clk_hw *phw;
	u32 i;
#ifndef CONFIG_CLK_ARTINCHIP_V2x
	unsigned long tmp, prrate, delta_tmp, delta = ULONG_MAX;
#else
	u32 tmp, prrate;
#endif

	phw = clk_hw_get_parent(hw);
#ifdef CONFIG_CLK_ARTINCHIP_V2x
	for (i = 0; i <= max_divn; i++) {
		tmp = (1 << i) * rate;
		prrate = clk_hw_round_rate(phw, tmp);
		if (prrate <= tmp) {
			*divn = i;
			*parent_rate = prrate;
			return;
		}
	}

	*divn = 0;
#else
	for (i = 1; i <= max_divn; i++) {
		/* 64-bit: i * rate overflows u32 for SCLK rates > ~68 MHz */
		tmp = (unsigned long)i * rate;
		prrate = clk_hw_round_rate(phw, tmp);
		delta_tmp = (prrate > tmp) ? prrate - tmp : tmp - prrate;
		if (delta_tmp < delta) {
			delta = delta_tmp;
			*divn = i;
			*parent_rate = prrate;
			if (!delta_tmp)
				return;
		}
	}
#endif
}

static void clk_disp_try_best_divider_pixclk(u32 rate, u32 parent_rate,
	u32 divm_max, u32 *divm, u32 divl_max, u32 *divl, u8 pix_divsel_mask,
	u8 *pix_divsel)
{
	u32 i, d, best_d = 1, best_i = 0;
	s64 err, best_err = S64_MAX;
	u8 best_sel = 0;

	/*
	 * Path 0 (pix_divsel = 0): parent / (2^divl * (divm + 1)).
	 * Search every power-of-2 stage and pick the closest divm with
	 * round-closest (the old code floored divm, so the result was
	 * systematically >= the request, up to ~1/divm_max off, and divl
	 * could overflow its field or divm underflow when the ratio was
	 * out of range).
	 */
	for (i = 0; i < divl_max; i++) {
		d = DIV_ROUND_CLOSEST_ULL(parent_rate, (u64)rate << i);
		if (d > divm_max)
			d = divm_max;
		if (d < 1)
			d = 1;
		err = (s64)((u64)2 * parent_rate -
			    (u64)2 * d * ((u64)1 << i) * rate);
		if (err < 0)
			err = -err;
		if (err < best_err) {
			best_err = err;
			best_d = d;
			best_i = i;
		}
	}

	/* Path 1 (pix_divsel = 1): fixed /3.5, i.e. parent * 2 / 7 */
	if (pix_divsel_mask >= 1) {
		err = (s64)((u64)2 * parent_rate - (u64)7 * rate);
		if (err < 0)
			err = -err;
		if (err < best_err) {
			best_err = err;
			best_sel = 1;
		}
	}

	/* Path 2 (pix_divsel = 2): fixed /4.5, i.e. parent * 2 / 9.
	 * Only considered when the pix_divsel field is at least 2 bits
	 * wide, otherwise selecting it would write past the field.
	 */
	if (pix_divsel_mask >= 2) {
		err = (s64)((u64)2 * parent_rate - (u64)9 * rate);
		if (err < 0)
			err = -err;
		if (err < best_err) {
			best_err = err;
			best_sel = 2;
		}
	}

	*divm = best_d - 1;
	*divl = best_i;
	*pix_divsel = best_sel;
}

static long clk_disp_mod_round_rate(struct clk_hw *hw,
				unsigned long rate, unsigned long *prate)
{
	struct clk_disp_mod *mod = to_clk_disp_mod(hw);
	u32 parent_rate, divn, divm, divl, rrate;
	u8 pix_divsel = 0;

	parent_rate = *prate;

	if (mod->divm_mask) {
		/* For pixclk */
		clk_disp_try_best_divider_pixclk(rate, parent_rate,
				mod->divm_mask + 1, &divm,
				mod->divl_mask + 1, &divl,
				mod->pix_divsel_mask, &pix_divsel);
		if (pix_divsel == 1 && mod->pix_divsel_bit >= 0)
			rrate = parent_rate * 2 / 7;
		else if (pix_divsel == 2 && mod->pix_divsel_bit >= 0)
			rrate = parent_rate * 2 / 9;
		else
			rrate = parent_rate / (divm + 1) / (1 << divl);
	} else if (mod->divn_mask) {
		/* For sclk */
		clk_disp_try_best_divider(hw, rate, prate, mod->divn_mask,
					  &divn);
#ifdef CONFIG_CLK_ARTINCHIP_V2x
		rrate = *prate / (1 << divn);
#else
		rrate = *prate / divn;
#endif
	} else
		return -EINVAL;

	return rrate;
}

static int clk_disp_mod_set_rate(struct clk_hw *hw, unsigned long rate,
				 unsigned long parent_rate)
{
	struct clk_disp_mod *mod = to_clk_disp_mod(hw);
	u32 divn, divm, divl, val;
	u8 pix_divsel = 0;

	val = readl(mod->reg);

	if (mod->divm_mask) {
		/* For pixclk */
		clk_disp_try_best_divider_pixclk(rate, parent_rate,
				mod->divm_mask + 1, &divm,
				mod->divl_mask + 1, &divl,
				mod->pix_divsel_mask, &pix_divsel);
		if (pix_divsel && mod->pix_divsel_bit >= 0) {
			val &= ~(mod->pix_divsel_mask << mod->pix_divsel_bit);
			val |= (pix_divsel << mod->pix_divsel_bit);
		} else {
			val &= ~((mod->pix_divsel_mask << mod->pix_divsel_bit) |
				 (mod->divm_mask << mod->divm_bit) |
				 (mod->divl_mask << mod->divl_bit));
			val |= (divm << mod->divm_bit) |
			       (divl << mod->divl_bit);
		}

		writel(val, mod->reg);
	} else if (mod->divn_mask) {
		/* For sclk */
		clk_disp_try_best_divider(hw, rate, &parent_rate, mod->divn_mask,
					  &divn);
		val &= ~(mod->divn_mask << mod->divn_bit);
#ifdef CONFIG_CLK_ARTINCHIP_V2x
		val |= (divn << mod->divn_bit);
#else
		val |= ((divn - 1) << mod->divn_bit);
		val |= DISP_SCLK_CLK_PRE_EN;
#endif

		writel(val, mod->reg);
	}

	return 0;
}

static int clk_disp_mod_save_context(struct clk_hw *hw)
{
	struct clk_disp_mod *mod = to_clk_disp_mod(hw);

	mod->saved_reg_val = readl(mod->reg);
	return 0;
}

static void clk_disp_mod_restore_context(struct clk_hw *hw)
{
	struct clk_disp_mod *mod = to_clk_disp_mod(hw);

	writel(mod->saved_reg_val, mod->reg);
}

#ifdef CONFIG_CLK_ARTINCHIP_V3x
static u8 clk_disp_mod_get_parent(struct clk_hw *hw)
{
	struct clk_disp_mod *mod = to_clk_disp_mod(hw);
	u32 reg_val;
	u8 index;

	reg_val = readl(mod->reg);
	index = (reg_val >> DISP_SCLK_CLK_SRC_SEL_SHIFT) & 0x1;

	return index;
}

static int clk_disp_mod_set_parent(struct clk_hw *hw, u8 index)
{
	struct clk_disp_mod *mod = to_clk_disp_mod(hw);
	u32 clk_sel = index;
	u32 reg_val;

	reg_val = readl(mod->reg);
	reg_val &= ~(DISP_SCLK_CLK_SRC_SEL);
	reg_val |= ((clk_sel & 0x1) << DISP_SCLK_CLK_SRC_SEL_SHIFT);

	writel(reg_val, mod->reg);

	return 0;
}

static int clk_disp_mod_div_determine_rate(struct clk_hw *hw,
				       struct clk_rate_request *req)
{
	unsigned long parent_rate, best_parent_rate, best_rate;
	struct clk_disp_mod *mod = to_clk_disp_mod(hw);
	struct clk_hw *parent_hw;
	u32 divn;

	if (mod->divn_mask) {
		parent_hw = clk_hw_get_parent(hw);
		if (!parent_hw) {
			pr_err("failed to get parent\n");
			return -EINVAL;
		}

		clk_disp_try_best_divider(hw, req->rate, &parent_rate,
					  mod->divn_mask, &divn);

		best_parent_rate = parent_rate;
		best_rate = parent_rate / divn;
	} else {
		return -EINVAL;
	}

	req->best_parent_hw = parent_hw;
	req->best_parent_rate = best_parent_rate;
	req->rate = best_rate;

	return 0;
}
#endif /* CONFIG_CLK_ARTINCHIP_V3x */

static const struct clk_ops clk_disp_mod_ops = {
#ifdef CONFIG_CLK_ARTINCHIP_V3x
	.get_parent = clk_disp_mod_get_parent,
	.set_parent = clk_disp_mod_set_parent,
	.determine_rate = clk_disp_mod_div_determine_rate,
#endif
	.prepare = clk_disp_mod_prepare,
	.recalc_rate = clk_disp_mod_recalc_rate,
	.round_rate = clk_disp_mod_round_rate,
	.set_rate = clk_disp_mod_set_rate,
	.save_context = clk_disp_mod_save_context,
	.restore_context = clk_disp_mod_restore_context,
};

struct clk_hw *aic_clk_hw_disp(void __iomem *base,
			const struct disp_clk_cfg *cfg)
{
	struct clk_disp_mod *mod;
	struct clk_init_data init = { };
	struct clk_hw *hw;
	int ret;

	mod = kzalloc(sizeof(*mod), GFP_KERNEL);
	if (!mod)
		return ERR_PTR(-ENOMEM);

	mod->reg = base + cfg->offset_reg;
	mod->divn_bit = cfg->divn_bit;
	mod->divn_mask = (1 << cfg->divn_width) - 1;
	mod->divm_bit = cfg->divm_bit;
	mod->divm_mask = (1 << cfg->divm_width) - 1;
	mod->divl_bit = cfg->divl_bit;
	mod->divl_mask = (1 << cfg->divl_width) - 1;
	mod->pix_divsel_bit = cfg->pix_divsel_bit;
	mod->pix_divsel_mask = (1 << cfg->pix_divsel_width) - 1;
	mod->name = cfg->name;

	init.name = cfg->name;
	init.ops = &clk_disp_mod_ops;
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
