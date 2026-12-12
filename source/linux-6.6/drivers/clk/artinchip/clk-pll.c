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
#include <linux/string.h>
#include <linux/delay.h>
#include "clk-aic.h"

#define AIC_PLL_NAME_MAX	16

#define PLL_LOCK_BIT		(17)
#define PLL_EN_BIT		(16)

#define PLL_FACTORN_BIT		(8)
#define PLL_FACTORN_MASK	(0xff)
#define PLL_FACTORN_MIN		(14)
#define PLL_FACTORN_MAX		(199)

#define PLL_FACTORM_BIT		(4)
#define PLL_FACTORM_MASK	(0x3)
#define PLL_FACTORM_MIN		(0)
#define PLL_FACTORM_MAX		(3)
#define PLL_FACTORM_EN_BIT	(19)

#define PLL_FACTORP_BIT		(0)
#define PLL_FACTORP_MASK	(0x1)
#define PLL_FACTORP_MIN		(0)
#define PLL_FACTORP_MAX		(1)

#define PLL_DITHER_EN_BIT	(24)
#define PLL_FRAC_EN_BIT		(20)
#define PLL_FRAC_DIV_BIT	(0)
#define PLL_FRAC_DIV_MASK	(0x1ffff)

#define PLL_OUT_MUX		(20)
#define PLL_OUT_SYS		(18)

#define PLL_SDM_AMP_BIT		(0)
#define PLL_SDM_FREQ_BIT	(17)
#define PLL_SDM_STEP_BIT	(20)
#define PLL_SDM_MODE_BIT	(29)
#define PLL_SDM_EN_BIT		(31)

#define PLL_SDM_AMP_MAX		(0x20000)
#define PLL_SDM_SPREAD_PPM	(10000)
#define PLL_SDM_SPREAD_FREQ	(33000)

#if defined(CONFIG_CLK_ARTINCHIP_V30) || defined(CONFIG_CLK_ARTINCHIP_V31)
#define PLL_STS_REG_OFFSET	(0xC)

#define PLL_SETUP_TUNE_MASK	(0x3)
#define PLL_LOCK_DET_EN		BIT(2)
#define PLL_LOCK_TUNE_MASK	BIT(3)
#define PLL_LOCK_STS		BIT(4)
#endif

struct clk_pll {
	struct clk_hw hw;
	const char *name;
	enum aic_pll_type type;
	void __iomem *gen_reg;
	void __iomem *fra_reg;
	void __iomem *sdm_reg;
	unsigned long min_rate;
	unsigned long max_rate;
	u32     saved_gen_reg_val;
	u32     saved_fra_reg_val;
	u32     saved_sdm_reg_val;
};

/* ALL chips:
 * Other vco of clock not change
 * The vco of pll_fra2 range from (768M~1560M) to (360M~1584M)
 */
static const struct pll_vco vco_arr[] = {
	{360000000, 2000000000, "pll_fra2"},
	{768000000, 1560000000,    "other"},
};

#define to_clk_pll(_hw) container_of(_hw, struct clk_pll, hw)

static int clk_pll_wait_lock(struct clk_pll *pll)
{
#if !defined(CONFIG_CLK_ARTINCHIP_V30) && !defined(CONFIG_CLK_ARTINCHIP_V31)
	udelay(200);

	return 0;
#else
	u32 val;
	unsigned long timeout = jiffies + HZ / 2;

	val = readl(pll->gen_reg + PLL_STS_REG_OFFSET);
	val &= ~PLL_SETUP_TUNE_MASK;
	val |= PLL_LOCK_TUNE_MASK | PLL_LOCK_DET_EN;
	writel(val, pll->gen_reg + PLL_STS_REG_OFFSET);

	while (time_before(jiffies, timeout)) {
		val = readl(pll->gen_reg + PLL_STS_REG_OFFSET);
		if (val & PLL_LOCK_STS)
			return 0;
	}

	pr_err("%s wait stable timeout\n", pll->name);
	return -EBUSY;
#endif
}

static void clk_pll_bypass(struct clk_pll *pll, bool bypass)
{
#ifdef CONFIG_CLK_ARTINCHIP_V2x
	u32 val;

	val = readl(pll->gen_reg);
	val &= ~(1 << PLL_OUT_MUX);
	val |= (!bypass << PLL_OUT_MUX);
	writel(val, pll->gen_reg);
#endif
}

static void clk_pll_enable_sdm(struct clk_pll *pll)
{
	u32 reg_val, ppm_max, sdm_amp, factor_n;
	u64 sdm_step;

	factor_n = (readl(pll->gen_reg) >> PLL_FACTORN_BIT) & PLL_FACTORN_MASK;

	ppm_max = 1000000 / (factor_n + 1);
	/* 1% spread */
	if (ppm_max < PLL_SDM_SPREAD_PPM)
		sdm_amp = 0;
	else
		sdm_amp = PLL_SDM_AMP_MAX -
			  PLL_SDM_SPREAD_PPM * PLL_SDM_AMP_MAX / ppm_max;

	/* SDM uses triangular wave, 33KHz by default */
	sdm_step = (u64)(PLL_SDM_AMP_MAX - sdm_amp) * 2 * PLL_SDM_SPREAD_FREQ;
	/* PLL parent clock freq is a fixed 24MHz */
	do_div(sdm_step, 24000000);
	if (sdm_step > 511)
		sdm_step = 511;

	reg_val = (1UL << PLL_SDM_EN_BIT) |
		  (2 << PLL_SDM_MODE_BIT) |
		  (sdm_step << PLL_SDM_STEP_BIT) |
		  (3 << PLL_SDM_FREQ_BIT) |
		  (sdm_amp << PLL_SDM_AMP_BIT);

	writel(reg_val, pll->sdm_reg);
}

static int clk_pll_prepare(struct clk_hw *hw)
{
	struct clk_pll *pll = to_clk_pll(hw);
	u32 val, sdm_en, sdm_bot;
	int ret = 0;

	val = readl(pll->gen_reg);
	val |= (1 << PLL_EN_BIT);
	writel(val, pll->gen_reg);

	ret = clk_pll_wait_lock(pll);
	if (unlikely(ret))
		return ret;

	val |= (1 << PLL_OUT_SYS);
	writel(val, pll->gen_reg);

	if (pll->type == AIC_PLL_SDM) {
		val = readl(pll->sdm_reg);
		sdm_en = val >> 31;
		sdm_bot = val & 0x1FFFF;

		/*
		 * When the PLL is fractional PLL, SDM_EN will also be set to 1,
		 * so SDM_BOT is needed to help determine whether the spreading
		 * function has been enabled.
		 */
		if (!sdm_en || !sdm_bot)
			clk_pll_enable_sdm(pll);
	} else if (pll->type == AIC_PLL_FRA && pll->sdm_reg) {
		/*
		 * Boot firmware may leave FRA PLLs in spread-spectrum SDM.
		 * Display parents need FRA mode: SDM_EN + triangle MODE only
		 * (no AMP/STEP), matching bare-metal fractional programming.
		 */
		val = readl(pll->sdm_reg);
		sdm_bot = val & 0x1FFFF;
		if (sdm_bot) {
			writel((1UL << PLL_SDM_EN_BIT) |
			       (2UL << PLL_SDM_MODE_BIT), pll->sdm_reg);
		}
	}

	return 0;
}

static void clk_pll_unprepare(struct clk_hw *hw)
{
	struct clk_pll *pll = to_clk_pll(hw);
	u32 val;

	val = readl(pll->gen_reg);
	val &= ~(1 << PLL_OUT_SYS);
	writel(val, pll->gen_reg);

	val &= ~(1 << PLL_EN_BIT);
	writel(val, pll->gen_reg);
}

static int clk_pll_is_prepared(struct clk_hw *hw)
{
	struct clk_pll *pll = to_clk_pll(hw);
	u32 reg_val = readl(pll->gen_reg);

	if ((reg_val & (1 << PLL_EN_BIT)) &&
	    (reg_val & (1 << PLL_OUT_SYS)))
		return 1;

	return 0;
}

static void clk_vco_select(struct clk_pll *pll,
			   unsigned long *min, unsigned long *max)
{
	const struct pll_vco *vco;

	for (int i = 0; i < (ARRAY_SIZE(vco_arr) - 1); i++) {
		vco = &vco_arr[i];
		if (strncmp(vco->name, pll->name, AIC_PLL_NAME_MAX) == 0) {
			*min = vco->vco_min;
			*max = vco->vco_max;
			return;
		}
	}
	*max = vco_arr[ARRAY_SIZE(vco_arr) - 1].vco_max;
	*min = vco_arr[ARRAY_SIZE(vco_arr) - 1].vco_min;
}

static unsigned long clk_pll_recalc_rate(struct clk_hw *hw,
					 unsigned long parent_rate)
{
	struct clk_pll *pll = to_clk_pll(hw);
	u32 factor_n, factor_m, factor_p, fra_in;
	u64 rate, rate_int, rate_fra;
	u8 fra_en = 0;

#ifdef CONFIG_CLK_ARTINCHIP_V2x
	/* PLL output mux is CLK_24M */
	if (!((readl(pll->gen_reg) >> PLL_OUT_MUX) & 0x1))
		return 24000000;
#endif

	factor_n = (readl(pll->gen_reg) >> PLL_FACTORN_BIT) & PLL_FACTORN_MASK;
	factor_m = (readl(pll->gen_reg) >> PLL_FACTORM_BIT) & PLL_FACTORM_MASK;
	factor_p = (readl(pll->gen_reg) >> PLL_FACTORP_BIT) & PLL_FACTORP_MASK;
	if (pll->type == AIC_PLL_FRA)
		fra_en = (readl(pll->fra_reg) >> PLL_FRAC_EN_BIT) & 0x1;

	if (pll->type == AIC_PLL_INT || !fra_en) {
		rate = parent_rate / (factor_p + 1) * (factor_n + 1) / (factor_m + 1);
	} else {
		fra_in = readl(pll->fra_reg) & PLL_FRAC_DIV_MASK;
		rate_int = parent_rate / (factor_p + 1) *
			   (factor_n + 1) / (factor_m + 1);
		rate_fra = (u64)parent_rate / (factor_p + 1) * fra_in;
		do_div(rate_fra, PLL_FRAC_DIV_MASK * (factor_m + 1));
		rate = rate_int + rate_fra;
	}
	return rate;
}

static long clk_pll_round_rate(struct clk_hw *hw, unsigned long rate,
			       unsigned long *prate)
{
	struct clk_pll *pll = to_clk_pll(hw);
	u32 factor_n, factor_m, factor_p;
	long rrate, vco_rate;
	unsigned long pll_vco_min, pll_vco_max;
	unsigned long parent_rate = *prate;
	unsigned long vco_clamped = 0;

	clk_vco_select(pll, &pll_vco_min, &pll_vco_max);

	if (pll->type != AIC_PLL_INT) {
		if (rate < pll->min_rate)
			return pll->min_rate;
		else if (pll->max_rate && rate > pll->max_rate)
			return pll->max_rate;

		else if (pll->type == AIC_PLL_FRA &&
			 rate >= pll_vco_min / (PLL_FACTORM_MASK + 1))
			return rate;
	}

	/* The frequency constraint of PLL_VCO is between 768M and 1560M
	*  But the PLL_VCO of pll_fra2 is between 360M and 1584M
	*/
	if (rate < pll_vco_max)
		factor_m = pll_vco_max / rate - 1;
	else
		factor_m = 0;

	/* Avoid factor_m == 2 (the /3 output divider). Prefer /4 (factor_m = 3)
	 * for a higher VCO, but fall back to /2 (factor_m = 1) when /4 would
	 * exceed pll_vco_max, which is always the case under the high-first
	 * selection above (3 * rate <= pll_vco_max < 4 * rate).
	 */
	if (factor_m == 2)
		factor_m = (4 * rate <= pll_vco_max) ? 3 : 1;

	if (factor_m > PLL_FACTORM_MASK)
		factor_m = PLL_FACTORM_MASK;

	vco_rate = (factor_m + 1) * rate;
	if (vco_rate < pll_vco_min) {
		vco_rate = pll_vco_min;
		vco_clamped = 1;
	}

	factor_p = (vco_rate % parent_rate) ? 1 : 0;

	/*
	 * The shortcuts below are only valid while the integer part still
	 * equals the request.  Once the VCO was clamped up it does not, so
	 * fall through and report what the divider really produces.
	 */
	if (!vco_clamped) {
		if (!factor_p)
			return rate;
		else if (!(vco_rate % (parent_rate / (factor_p + 1))))
			return rate;
	}

	factor_n = vco_rate / parent_rate * (factor_p + 1) - 1;

	rrate = parent_rate / (factor_p + 1) * (factor_n + 1) / (factor_m + 1);

	return rrate;
}

static int clk_pll_set_rate(struct clk_hw *hw, unsigned long rate,
			    unsigned long parent_rate)
{
	u32 factor_n, factor_m, factor_p, reg_val;
	u64 val, fra_in = 0;
	u8 fra_en, factor_m_en;
	u32 sdm_en, icp;
	unsigned long vco_rate, vco_freq, pll_vco_min, pll_vco_max;
	struct clk_pll *pll = to_clk_pll(hw);

	clk_vco_select(pll, &pll_vco_min, &pll_vco_max);

#ifdef CONFIG_CLK_ARTINCHIP_V2x
	if (rate == 24000000) {
		val = readl(pll->gen_reg);
		val &= ~(1 << PLL_OUT_MUX);
		writel(val, pll->gen_reg);
		return 0;
	}
#endif

	/* Switch the output of PLL to 24MHz */
	clk_pll_bypass(pll, true);

	/* Calculate PLL parameters.
	 * The frequency constraint of PLL_VCO is between 768M and 1560M
	 * But the PLL_VCO of pll_fra2 is between 360M and 1584M
	 * Prefer the highest available VCO instead of the lowest: a higher
	 * VCO reduces jitter and is friendlier to display interfaces. This
	 * also keeps set_rate consistent with clk_pll_round_rate().
	 */
	if (rate < pll_vco_max)
		factor_m = pll_vco_max / rate - 1;
	else
		factor_m = 0;

	/* Avoid factor_m == 2 (the /3 output divider). Prefer /4 (factor_m = 3)
	 * for a higher VCO, but fall back to /2 (factor_m = 1) when /4 would
	 * exceed pll_vco_max, which is always the case under the high-first
	 * selection above (3 * rate <= pll_vco_max < 4 * rate).
	 */
	if (factor_m == 2)
		factor_m = (4 * rate <= pll_vco_max) ? 3 : 1;

	if (factor_m > PLL_FACTORM_MASK)
		factor_m = PLL_FACTORM_MASK;

	if (factor_m)
		factor_m_en = 1;
	else
		factor_m_en = 0;

	vco_rate = (factor_m + 1) * rate;
	if (vco_rate < pll_vco_min)
		vco_rate = pll_vco_min;

	factor_p = (vco_rate % parent_rate) ? 1 : 0;
	factor_n = vco_rate * (factor_p + 1) / parent_rate - 1;

	reg_val = readl(pll->gen_reg);
	reg_val &= ~0xFFFF;
#if defined(CONFIG_CLK_ARTINCHIP_V30) || defined(CONFIG_CLK_ARTINCHIP_V31)
	reg_val &= ~BIT(19);
	reg_val |= (factor_n << PLL_FACTORN_BIT) |
		(factor_m << PLL_FACTORM_BIT) |
		(factor_p << PLL_FACTORP_BIT);
#else
	reg_val |= (factor_m_en << PLL_FACTORM_EN_BIT) |
			(factor_n << PLL_FACTORN_BIT) |
			(factor_m << PLL_FACTORM_BIT) |
			(factor_p << PLL_FACTORP_BIT);
#endif
	/* Select PLL_ICP by the actual VCO frequency (derived from the final
	 * factor_p/factor_n), mirroring the hardware reference
	 * cmu_pll_set_factor(): each band is a base code plus a fixed offset
	 * of 2. Spread-spectrum (SDM) PLLs always use PLL_ICP = 0, per
	 * cmu_pll_set_sdm_factor().
	 */
	if (pll->type == AIC_PLL_SDM) {
		icp = 0;
	} else {
		vco_freq = parent_rate / (factor_p + 1) * (factor_n + 1);
		icp = (vco_freq <  384000000) ? (0x5 + 2) :
		      (vco_freq <  768000000) ? (0x8 + 2) :
		      (vco_freq < 1536000000) ? (0xb + 2) :
		      (vco_freq < 3072000000) ? (0xf + 2) : (0x13 + 2);
	}
	reg_val &= ~(0x1f << 24);
	reg_val |= (icp << 24);
	writel(reg_val, pll->gen_reg);

	if (pll->type == AIC_PLL_FRA) {
		val = rate % ((u64)parent_rate * (factor_n + 1) /
			      (factor_m + 1) / (factor_p + 1));
		fra_en = val ? 1 : 0;
		if (fra_en) {
			fra_in = val * (factor_p + 1) *
				 (factor_m + 1) * PLL_FRAC_DIV_MASK;
			do_div(fra_in, parent_rate);
		}
		/* Configure fractional division */
		writel(fra_en << PLL_FRAC_EN_BIT | fra_in, pll->fra_reg);
		/* When using decimal division, do not configure spreading
		 * parameters. Only set SDM_EN=1 and SDM_MODE=2 (triangle wave)
		 * for fractional divider to take effect.
		 */
		sdm_en = (1UL << PLL_SDM_EN_BIT) | (2UL << PLL_SDM_MODE_BIT);
		writel(sdm_en, pll->sdm_reg);
	}

	reg_val = readl(pll->gen_reg);
	reg_val |= (1 << PLL_OUT_SYS | 1 << PLL_EN_BIT);
	writel(reg_val, pll->gen_reg);

	if (!clk_pll_wait_lock(pll)) {
		clk_pll_bypass(pll, false);
	} else {
		pr_err("%s not lock\n", pll->name);
		return -EAGAIN;
	}

	return 0;
}

static int clk_pll_save_context(struct clk_hw *hw)
{
	struct clk_pll *pll = to_clk_pll(hw);

	if (pll->type == AIC_PLL_SDM)
		pll->saved_sdm_reg_val = readl(pll->sdm_reg);
	else if (pll->type == AIC_PLL_FRA) {
		pll->saved_fra_reg_val = readl(pll->fra_reg);
		if (pll->sdm_reg)
			pll->saved_sdm_reg_val = readl(pll->sdm_reg);
	}

	pll->saved_gen_reg_val = readl(pll->gen_reg);

	return 0;
}

static void clk_pll_restore_context(struct clk_hw *hw)
{
	struct clk_pll *pll = to_clk_pll(hw);

	if (clk_pll_is_prepared(hw))
		return;

	if (pll->type == AIC_PLL_SDM)
		writel(pll->saved_sdm_reg_val, pll->sdm_reg);
	else if (pll->type == AIC_PLL_FRA) {
		writel(pll->saved_fra_reg_val, pll->fra_reg);
		if (pll->sdm_reg)
			writel(pll->saved_sdm_reg_val, pll->sdm_reg);
	}

	pll->saved_gen_reg_val &= ~((1 << PLL_OUT_SYS) | (1 << PLL_EN_BIT));
	writel(pll->saved_gen_reg_val, pll->gen_reg);

	clk_pll_prepare(hw);
}

static const struct clk_ops clk_pll_ops = {
	.prepare	= clk_pll_prepare,
	.unprepare	= clk_pll_unprepare,
	.is_prepared	= clk_pll_is_prepared,
	.recalc_rate	= clk_pll_recalc_rate,
	.round_rate	= clk_pll_round_rate,
	.set_rate	= clk_pll_set_rate,
	.save_context   = clk_pll_save_context,
	.restore_context = clk_pll_restore_context,
};

struct clk_hw *aic_clk_hw_pll(void __iomem *base, const struct pll_clk_cfg *cfg)
{
	struct clk_init_data init = { };
	struct clk_pll *pll;
	struct clk_hw *hw;
	int ret;

	pll = kzalloc(sizeof(*pll), GFP_KERNEL);
	if (!pll)
		return ERR_PTR(-ENOMEM);

	switch (cfg->type) {
	case AIC_PLL_INT:
		pll->fra_reg = 0;
		pll->sdm_reg = 0;
		break;
	case AIC_PLL_FRA:
		pll->fra_reg = base + cfg->offset_fra;
		pll->sdm_reg = base + cfg->offset_sdm;
		break;
	case AIC_PLL_SDM:
		pll->sdm_reg = base + cfg->offset_sdm;
		break;
	default:
		break;
	}

	pll->gen_reg = base + cfg->offset_gen;
	pll->name = cfg->name;
	pll->type = cfg->type;
	pll->min_rate = cfg->min_rate;
	pll->max_rate = cfg->max_rate;

	init.name = cfg->name;
	init.ops = &clk_pll_ops;
	init.flags = CLK_GET_RATE_NOCACHE | cfg->flags;
	init.parent_names = cfg->parent_names;
	init.num_parents = cfg->num_parents;

	pll->hw.init = &init;
	hw = &pll->hw;

	ret = clk_hw_register(NULL, hw);
	if (ret) {
		kfree(pll);
		return ERR_PTR(ret);
	}

	if (pll->min_rate || pll->max_rate)
		clk_hw_set_rate_range(hw, pll->min_rate, pll->max_rate);

	return hw;
}
