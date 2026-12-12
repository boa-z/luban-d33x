// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Copyright (c) 2025-2026 ArtInChip Inc.
 */

#ifdef __CPPCHECK__
#define BITS_PER_LONG 64	/* 64-bit target */
#endif

#include <common.h>
#include <command.h>
#include <clk-uclass.h>
#include <dm.h>
#include <dt-structs.h>
#include <errno.h>
#include <time.h>
#include <asm/io.h>
#include <dm/device-internal.h>
#include <dm/lists.h>
#include <dm/uclass-internal.h>
#include <linux/delay.h>
#include <div64.h>
#include <log.h>
#include "clk-aic-v2.h"
#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V30) || CONFIG_IS_ENABLED(CLK_ARTINCHIP_V31)
#include <dt-bindings/clock/artinchip,aic-cmu-v30.h>
#endif

#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V30) || CONFIG_IS_ENABLED(CLK_ARTINCHIP_V31)
#define PLL_STS_REG_OFFSET	(0xC)

#define PLL_SETUP_TUNE_MASK	(0x3)
#define PLL_LOCK_DET_EN		BIT(2)
#define PLL_LOCK_TUNE_MASK	BIT(3)
#define PLL_LOCK_STS		BIT(4)

#define CLK_R_PLL_INT_CFG_REG	(0x0F00)	/* R PLL INT */
#endif

#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V31)

#define DPLL_CFG1_REG_OFFSET	(0x4)
#define DPLL_MFAC_SHIFT		(16)
#define DPLL_NFAC_DIV		(0x10000)

#define DPLL_ENABLE		(0xF00000E0)
#define DPLL_SUB_EN		BIT(31)
#define DPLL_GATING		BIT(28)

#define DPLL_OUT_EN		BIT(28)
#define DPLL_DISABLE		(0x40000000)
#endif

/* ALL chips:
 * Other vco of clock not change
 * The vco of pll_fra2 range from (768M~1560M) to (360M~1584M)
 *
 * Different clock version need to be distinguished
 */
static const struct pll_vco vco_arr[] = {
#ifdef CONFIG_CLK_ARTINCHIP_CMU_V1_0
	{360000000, 1584000000,  8},
#endif
#ifdef CONFIG_CLK_ARTINCHIP_CMU_V2_0
	{360000000, 1584000000, 17},
#endif
#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V30) || CONFIG_IS_ENABLED(CLK_ARTINCHIP_V31)
	{360000000, 2000000000, CLK_PLL_FRA2},
#endif
	{768000000, 1560000000, 0},
};

static void clk_vco_select(struct aic_pll *pll,
			   unsigned long *min, unsigned long *max)
{
	const struct pll_vco *vco;

	for (int i = 0; i < ARRAY_SIZE(vco_arr); i++) {
		vco = &vco_arr[i];
		if (pll->id == vco->id) {
			*min = vco->vco_min;
			*max = vco->vco_max;
			return;
		}
	}
	*min = vco_arr[ARRAY_SIZE(vco_arr) - 1].vco_min;
	*max = vco_arr[ARRAY_SIZE(vco_arr) - 1].vco_max;
}

static enum aic_clk_type aic_get_clk_info(struct aic_clk_tree *tree, u32 id,
					  u32 *index)
{
	int i;

	for (i = 0; i < tree->fixed_rate_cnt; i++) {
		if (id == tree->fixed_rate[i].id) {
			*index = i;
			return AIC_CLK_FIXED_RATE;
		}
	}

	for (i = 0; i < tree->pll_cnt; i++) {
		if (id == tree->plls[i].id) {
			*index = i;
			return AIC_CLK_PLL;
		}
	}

	for (i = 0; i < tree->fixed_parent_cnt; i++) {
		if (id == tree->fixed_parent_clk[i].id) {
			*index = i;
			return AIC_CLK_FIXED_PARENT;
		}
	}

	for (i = 0; i < tree->multi_parent_cnt; i++) {
		if (id == tree->multi_parent_clk[i].id) {
			*index = i;
			return AIC_CLK_MULTI_PARENT;
		}
	}

	for (i = 0; i < tree->auth_cnt; i++) {
		if (id == tree->auth_clk[i].id) {
			*index = i;
			return AIC_CLK_AUTH;
		}
	}

	return AIC_CLK_UNKNOWN;
}

static ulong fixed_rate_clk_get_rate(struct clk *clk, int index)
{
	struct aic_clk_priv *priv = dev_get_priv(clk->dev);
	struct aic_clk_tree *tree = priv->tree;

	return tree->fixed_rate[index].rate;
}

static ulong artinchip_get_parent_rate(struct clk *clk, u32 id)
{
	struct clk parent = {.id = id, .dev = clk->dev };

	return clk_get_rate(&parent);
}

static int pll_clk_wait_lock(struct aic_clk_priv *priv, struct aic_pll *pll)
{
#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V31)
	if (pll->sub_type == AIC_PLL_DPLL) {
		udelay(200);
		return 0;
	}
#endif

#if !CONFIG_IS_ENABLED(CLK_ARTINCHIP_V30) && !CONFIG_IS_ENABLED(CLK_ARTINCHIP_V31)
	udelay(200);

	return 0;
#else
	u32 val;
	ulong timeout = get_timer(0) + 500;

	val = readl((uchar *)priv->base + pll->gen_reg + PLL_STS_REG_OFFSET);
	val &= ~PLL_SETUP_TUNE_MASK;
	val |= PLL_LOCK_TUNE_MASK | PLL_LOCK_DET_EN;
	writel(val, (uchar *)priv->base + pll->gen_reg + PLL_STS_REG_OFFSET);

	while (get_timer(0) < timeout) {
		val = readl((uchar *)priv->base + pll->gen_reg + PLL_STS_REG_OFFSET);
		if (val & PLL_LOCK_STS)
			return 0;
	}

	log_err("pll %x wait stable timeout\n", pll->gen_reg);
	return -EBUSY;
#endif
}

static int pll_clk_enable(struct clk *clk, int index)
{
	u32 value;
	struct aic_clk_priv *priv = dev_get_priv(clk->dev);
	struct aic_clk_tree *tree = priv->tree;
	struct aic_pll *pll = &tree->plls[index];

#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V31)
	if (pll->sub_type == AIC_PLL_DPLL) {
		/* Already driving: cycling bit31 resets the sub-module and
		 * would drop the clock a running CPU may be fetching from.
		 */
		value = readl((uchar *)priv->base + pll->gen_reg +
			      DPLL_CFG1_REG_OFFSET);
		if ((value & (DPLL_SUB_EN | DPLL_GATING)) ==
		    (DPLL_SUB_EN | DPLL_GATING))
			return 0;

		writel(DPLL_DISABLE, (uchar *)priv->base + pll->gen_reg +
		       DPLL_CFG1_REG_OFFSET);
		udelay(10);
		writel(DPLL_ENABLE, (uchar *)priv->base + pll->gen_reg +
		       DPLL_CFG1_REG_OFFSET);
		pll_clk_wait_lock(priv, pll);

		return 0;
	}
#endif

	value = readl((uchar *)priv->base +  pll->gen_reg);
	value |= (1 << 16);
	writel(value, (uchar *)priv->base +  pll->gen_reg);

	if (pll_clk_wait_lock(priv, pll))
		return -EBUSY;

	value |= (1 << 18);
	writel(value, (uchar *)priv->base +  pll->gen_reg);

	return 0;
}

static int pll_clk_disable(struct clk *clk, int index)
{
	u32 value;
	struct aic_clk_priv *priv = dev_get_priv(clk->dev);
	struct aic_clk_tree *tree = priv->tree;
	struct aic_pll *pll = &tree->plls[index];

#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V31)
	if (pll->sub_type == AIC_PLL_DPLL) {
		/* CFG0 bit16 is part of NFAC on a DPLL, not an enable. */
		value = readl((uchar *)priv->base +  pll->gen_reg);
		value &= ~DPLL_OUT_EN;
		writel(value, (uchar *)priv->base +  pll->gen_reg);

		writel(DPLL_DISABLE, (uchar *)priv->base + pll->gen_reg +
		       DPLL_CFG1_REG_OFFSET);

		return 0;
	}
#endif

	value = readl((uchar *)priv->base +  pll->gen_reg);
	value &= ~(1 << 16);
	writel(value, (uchar *)priv->base +  pll->gen_reg);

	return 0;
}

static ulong pll_clk_get_rate(struct clk *clk, int index)
{
	u32 value, div_p, div_n, div_m, fra_in;
	u64 rate, rate_int, rate_fra;
	u32 fra_en = 0;
	struct aic_clk_priv *priv = dev_get_priv(clk->dev);
	struct aic_clk_tree *tree = priv->tree;
	struct aic_pll *pll = &tree->plls[index];

#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V31)
	if (pll->sub_type == AIC_PLL_DPLL) {
		u32 mfac, nfac;

		value = readl((uchar *)priv->base +  pll->gen_reg);
		mfac = (value >> DPLL_MFAC_SHIFT) & 0xff;
		nfac = value & 0xffff;

		return (ulong)(24000000ULL * mfac +
			       24000000ULL * nfac / DPLL_NFAC_DIV);
	}
#endif

	value = readl((uchar *)priv->base +  pll->gen_reg);

	div_p = (value & 0x01);
	div_m = (value >> 4) & 0x03;
	div_n = (value >> 8) & 0xff;

	if (pll->sub_type == AIC_PLL_FRA)
		fra_en = readl((uchar *)priv->base +  pll->frac_reg) & (1 << 20);

	if (pll->sub_type == AIC_PLL_INT || !fra_en)
		rate = 24000000 / (div_p + 1) * (div_n + 1) / (div_m + 1);
	else {
		fra_in = readl((uchar *)priv->base +  pll->frac_reg) & 0x1FFFF;
		rate_int = 24000000 / (div_p + 1) * (div_n + 1) / (div_m + 1);
		rate_fra = (u64)24000000 / (div_p + 1) * fra_in;
		do_div(rate_fra, 0x1FFFF * (div_m + 1));
		rate = rate_int + rate_fra;
	}

	return rate;
}

static ulong pll_clk_round_rate(struct clk *clk, ulong rate, int index)
{
	u32 factor_n, factor_m, factor_p;
	ulong rrate, vco_rate, pll_vco_min, pll_vco_max;
	bool vco_clamped = false;
	struct aic_clk_priv *priv = dev_get_priv(clk->dev);
	struct aic_clk_tree *tree = priv->tree;
	struct aic_pll *pll = &tree->plls[index];

	/* DPLL factor granularity is 24M / 2^16, round to the request */
	if (pll->sub_type == AIC_PLL_DPLL)
		return rate;

	clk_vco_select(pll, &pll_vco_min, &pll_vco_max);

	if (pll->sub_type != AIC_PLL_INT) {
		if (rate < pll->min_rate)
			return pll->min_rate;
		else if (pll->max_rate && rate > pll->max_rate)
			return pll->max_rate;
		/*
		 * factor_m is at most 3, so the output cannot fall below
		 * vco_min / 4; only answer with the request when the PLL
		 * can really produce it.
		 */
		else if (pll->sub_type == AIC_PLL_FRA &&
			 rate >= pll_vco_min / 4)
			return rate;
	}

	/* The frequency constraint of PLL_VCO is between 768M and 1560M
	 * But the PLL_VCO of pll_fra2 is between 360M and 1584M
	 */
	if (rate < pll_vco_max)
		factor_m = pll_vco_max / rate - 1;
	else
		factor_m = 0;

	/* Avoid factor_m == 2 */
	if (factor_m == 2)
		factor_m = 3;

	if (factor_m > 3)
		factor_m = 3;

	vco_rate = (factor_m + 1) * rate;
	if (vco_rate < pll_vco_min) {
		vco_rate = pll_vco_min;
		vco_clamped = true;
	}

	factor_p = (vco_rate % 24000000) ? 1 : 0;

	/* Only valid while the VCO was not clamped up */
	if (!vco_clamped) {
		if (!factor_p)
			return rate;
		else if (!(vco_rate % (24000000 / (factor_p + 1))))
			return rate;
	}

	factor_n = vco_rate / 24000000 * (factor_p + 1)   - 1;

	rrate = 24000000 / (factor_p + 1) * (factor_n + 1) / (factor_m + 1);

	return rrate;
}


static ulong pll_clk_set_rate(struct clk *clk, ulong rate, int index)
{
	u32 reg_val, factor_p, factor_n, factor_m, sdm_en;
	u64 val, fra_in = 0;
	u8 fra_en;
	ulong vco_rate, pll_vco_min, pll_vco_max;
#ifdef CONFIG_CLK_ARTINCHIP_PLL_SDM
	u32 ppm_max, sdm_amp, sdm_step;
#endif
	struct aic_clk_priv *priv = dev_get_priv(clk->dev);
	struct aic_clk_tree *tree = priv->tree;
	struct aic_pll *pll = &tree->plls[index];

#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V31)
	if (pll->sub_type == AIC_PLL_DPLL) {
		u32 mfac = rate / 24000000;
		u32 nfac = 0;
		u32 rem = rate % 24000000;

		if (rem)
			nfac = (u32)((u64)rem * DPLL_NFAC_DIV / 24000000);

		writel((mfac << DPLL_MFAC_SHIFT) | nfac,
		       (uchar *)priv->base +  pll->gen_reg);

		return 0;
	}
#endif

	clk_vco_select(pll, &pll_vco_min, &pll_vco_max);

	/* Calculate PLL parameters.
	 * The frequency constraint of PLL_VCO is between 768M and 1560M
	 * But the PLL_VCO of pll_fra2 is between 360M and 2000M
	 * Take the highest VCO that fits, like round_rate() does: a higher
	 * VCO jitters less on display interfaces.
	 */
	if (rate < pll_vco_max)
		factor_m = pll_vco_max / rate - 1;
	else
		factor_m = 0;

	/* Avoid factor_m == 2 (the /3 output divider): prefer /4 for a higher
	 * VCO, but fall back to /2 when /4 would exceed pll_vco_max, which
	 * under the selection above is always the case (3 * rate <=
	 * pll_vco_max < 4 * rate).
	 */
	if (factor_m == 2)
		factor_m = (4 * rate <= pll_vco_max) ? 3 : 1;

	if (factor_m > 3)
		factor_m = 3;

	vco_rate = (factor_m + 1) * rate;
	if (vco_rate < pll_vco_min)
		vco_rate = pll_vco_min;

	factor_p = (vco_rate % 24000000) ? 1 : 0;
	factor_n = vco_rate * (factor_p + 1) / 24000000  - 1;

	reg_val = readl((uchar *)priv->base +  pll->gen_reg);
	reg_val &= ~0xFFFF;
#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V30) || CONFIG_IS_ENABLED(CLK_ARTINCHIP_V31)
	reg_val &= ~BIT(19);
	reg_val |= (factor_n << 8) | (factor_m << 4) | (factor_p << 0);
#else
	reg_val |= ((factor_m ? 1 : 0) << 19) | (factor_n << 8) |
		   (factor_m << 4) | (factor_p << 0);
#endif
	/* If SDM enable, set PLL_ICP = 0 */
	if (pll->sub_type == AIC_PLL_SDM)
		reg_val &= ~(0x1F << 24);
	writel(reg_val, (uchar *)priv->base +  pll->gen_reg);

	if (pll->sub_type == AIC_PLL_FRA) {
		val = rate % (24000000 * (factor_n + 1) /
			      (factor_m + 1) / (factor_p + 1));
		fra_en = val ? 1 : 0;
		if (fra_en) {
			fra_in = val * (factor_p + 1) *
				 (factor_m + 1) * 0x1FFFF;
			do_div(fra_in, 24000000);
		}
		/* Configure fractional division */
		writel(fra_en << 20 | fra_in, (uchar *)priv->base +  pll->frac_reg);
		/* when using decimal divsion, do not configure spreading parameters */
		sdm_en = (1UL << 31) | (2UL << 29);
		writel(sdm_en, (uchar *)priv->base +  pll->sdm_reg);
	}

#ifdef CONFIG_CLK_ARTINCHIP_PLL_SDM
	if (pll->sub_type == AIC_PLL_SDM) {
		ppm_max = 1000000 / (factor_n + 1);
		/* 1% spread */
		if (ppm_max < PLL_SDM_SPREAD_PPM)
			sdm_amp = 0;
		else
			sdm_amp = PLL_SDM_AMP_MAX -
				PLL_SDM_SPREAD_PPM * PLL_SDM_AMP_MAX / ppm_max;

		/* SDM uses triangular wave, 33KHz by default  */
		sdm_step = (u64)(PLL_SDM_AMP_MAX - sdm_amp) * 2 *
				PLL_SDM_SPREAD_FREQ / 24000000;
		if (sdm_step > 511)
			sdm_step = 511;

		reg_val = (1UL << 31) | (2 << PLL_SDM_MODE_BIT) |
			  (sdm_step << PLL_SDM_STEP_BIT) |
			  (3 << PLL_SDM_FREQ_BIT) |
			  (sdm_amp << PLL_SDM_AMP_BIT);

		writel(reg_val, (uchar *)priv->base +  pll->sdm_reg);
	}
#endif

	/* Re-enable the PLL and wait for it to lock */
	reg_val = readl((uchar *)priv->base +  pll->gen_reg);
	reg_val |= (1 << 18) | (1 << 16);
	writel(reg_val, (uchar *)priv->base +  pll->gen_reg);

	if (pll_clk_wait_lock(priv, pll))
		log_err("pll %x not lock\n", pll->gen_reg);

	return 0;
}

static int auth_clk_write_request(struct aic_clk_priv *priv, struct aic_auth_clk *auth_clk)
{
	u32 val;

	val = (auth_clk->key_code << auth_clk->key_bit) | auth_clk->reg;
	writel(val, (uchar *)priv->base +  auth_clk->wr_auth_reg);

	udelay(100);

	val = readl((uchar *)priv->base +  auth_clk->wr_auth_reg);
	if (!(val & (1 << auth_clk->wr_auth_bit))) {
		log_err("Failed to request authorize clk: %x\n", auth_clk->reg);
		return -EIO;
	}

	return 0;
}

static int auth_clk_write(struct aic_clk_priv *priv, struct aic_auth_clk *auth_clk, u32 val)
{
	int ret;

	ret = auth_clk_write_request(priv, auth_clk);
	if (ret)
		return ret;

	writel(val, (uchar *)priv->base +  auth_clk->reg);

	return 0;
}

static int auth_clk_enable(struct clk *clk, int index)
{
	u32 val, i;
	struct aic_clk_priv *priv = dev_get_priv(clk->dev);
	struct aic_clk_tree *tree = priv->tree;
	struct aic_auth_clk *auth_clk = &tree->auth_clk[index];

	if (!auth_clk->table_gates) {
		log_err("auth_clk %x does not have valid table_gates\n", auth_clk->reg);
		return 0;
	}

	if (auth_clk->table_gates[0] < 0)
		return 0;

	val = readl((uchar *)priv->base +  auth_clk->reg);

	for (i = 0; i < auth_clk->num_gates; i++) {
		val |= (1 << auth_clk->table_gates[i]);
		auth_clk_write(priv, auth_clk, val);
	}

	return 0;
}

static int auth_clk_disable(struct clk *clk, int index)
{
	u32 val, i;
	struct aic_clk_priv *priv = dev_get_priv(clk->dev);
	struct aic_clk_tree *tree = priv->tree;
	struct aic_auth_clk *auth_clk = &tree->auth_clk[index];

	if (!auth_clk->table_gates) {
		log_err("auth_clk %x does not have valid table_gates\n", auth_clk->reg);
		return 0;
	}

	if (auth_clk->table_gates[0] < 0)
		return 0;

	val = readl((uchar *)priv->base +  auth_clk->reg);

	for (i = 0; i < auth_clk->num_gates; i++) {
		val &= ~(1 << auth_clk->table_gates[i]);
		auth_clk_write(priv, auth_clk, val);
	}

	return 0;
}

static void try_best_divider(u32 rate, u32 parent_rate, u32 max_div, u32 *div)
{
	s64 delta = (s64)parent_rate - (s64)rate;
	s64 cur;
	u32 i, best_div = 1;

	if (delta < 0)
		delta = -delta;

	for (i = 2; i <= max_div; i++) {
		cur = (s64)parent_rate - (s64)i * rate;
		if (cur < 0)
			cur = -cur;

		if (cur < delta) {
			delta = cur;
			best_div = i;
		}
	}

	*div = best_div;
}

/*
 * Map a raw mux SEL to the index of the parent[] entry it really selects.
 * A two-level mux gives one SEL to two sources, told apart by the sub-mux
 * bit, so the register value is not the parent[] index.
 */
static int auth_clk_logical_parent(struct aic_clk_priv *priv,
				   struct aic_auth_clk *auth_clk, u32 sel)
{
	u32 sub = 0;
	int i;

	if (!auth_clk->mux2)
		return sel;

	if (auth_clk->sub_mux_reg) {
		u32 val = readl((uchar *)priv->base + auth_clk->sub_mux_reg);

		sub = (val >> auth_clk->sub_mux_bit) & 1;
	}

	for (i = 0; i < auth_clk->num_mux2; i++) {
		if (auth_clk->mux2[i].sel != sel)
			continue;
		if (auth_clk->mux2[i].sub < 0 ||
		    (u32)auth_clk->mux2[i].sub == sub)
			return i;
	}

	return -1;
}

static ulong auth_clk_set_rate(struct clk *clk, ulong rate, int index)
{
	u32 val, parent_index, parent_rate, div, div_max, div_mask;
	int logical;
	struct aic_clk_priv *priv = dev_get_priv(clk->dev);
	struct aic_clk_tree *tree = priv->tree;
	struct aic_auth_clk *auth_clk = &tree->auth_clk[index];

	if (!auth_clk->table_div) {
		log_err("auth_clk %x does not have valid table_div\n", auth_clk->reg);
		return -EINVAL;
	}

	val = readl((uchar *)priv->base +  auth_clk->reg);

	parent_index = (val >> auth_clk->mux_bit) & auth_clk->mux_mask;
	if (parent_index >= auth_clk->parent_cnt) {
		log_err("auth_clk %x get invalid parent index\n", auth_clk->reg);
		return -EINVAL;
	}

	if (!auth_clk->mux2 && auth_clk->parent_cnt != auth_clk->num_div) {
		log_err("auth_clk %x parent number is not equal to divider number!\n",
			auth_clk->reg);
		return -EINVAL;
	}

	/* A two-level mux has fewer dividers than parents: table_div[] is
	 * indexed by the raw SEL, parent[] by the logical parent index.
	 */
	if (parent_index >= auth_clk->num_div) {
		log_err("auth_clk %x get invalid divider index\n", auth_clk->reg);
		return -EINVAL;
	}

	logical = auth_clk_logical_parent(priv, auth_clk, parent_index);
	if (logical < 0 || logical >= auth_clk->parent_cnt) {
		log_err("auth_clk %x get invalid parent index\n", auth_clk->reg);
		return -EINVAL;
	}

	if (auth_clk->table_div[parent_index].shift < 0)
		return 0;

	div_max = 1 << auth_clk->table_div[parent_index].wd.width;
	parent_rate = artinchip_get_parent_rate(clk, auth_clk->parent[logical]);
	try_best_divider(rate, parent_rate, div_max, &div);
	div_mask = div_max - 1;

	val &= ~(div_mask << auth_clk->table_div[parent_index].shift);
	val |= (div - 1) << auth_clk->table_div[parent_index].shift;
	auth_clk_write(priv, auth_clk, val);

	return 0;
}

static ulong auth_clk_get_rate(struct clk *clk, int index)
{
	u32 val, parent_index, parent_rate, rate, div, div_mask;
	int logical;
	struct aic_clk_priv *priv = dev_get_priv(clk->dev);
	struct aic_clk_tree *tree = priv->tree;
	struct aic_auth_clk *auth_clk = &tree->auth_clk[index];

	if (!auth_clk->table_div) {
		log_err("auth_clk %x does not have valid table_div\n", auth_clk->reg);
		return -EINVAL;
	}

	val = readl((uchar *)priv->base +  auth_clk->reg);

	parent_index = (val >> auth_clk->mux_bit) & auth_clk->mux_mask;
	if (parent_index >= auth_clk->parent_cnt) {
		log_err("auth_clk %x get invalid parent index\n", auth_clk->reg);
		return -EINVAL;
	}

	if (!auth_clk->mux2 && auth_clk->parent_cnt != auth_clk->num_div) {
		log_err("auth_clk %x parent number is not equal to divider number!\n",
			auth_clk->reg);
		return -EINVAL;
	}

	/* A two-level mux has fewer dividers than parents: table_div[] is
	 * indexed by the raw SEL, parent[] by the logical parent index.
	 */
	if (parent_index >= auth_clk->num_div) {
		log_err("auth_clk %x get invalid divider index\n", auth_clk->reg);
		return -EINVAL;
	}

	logical = auth_clk_logical_parent(priv, auth_clk, parent_index);
	if (logical < 0 || logical >= auth_clk->parent_cnt) {
		log_err("auth_clk %x get invalid parent index\n", auth_clk->reg);
		return -EINVAL;
	}

	parent_rate = artinchip_get_parent_rate(clk, auth_clk->parent[logical]);

	if (auth_clk->table_div[parent_index].shift < 0) {
		rate = parent_rate / auth_clk->table_div[parent_index].wd.div;
	} else {
		div_mask = (1 << auth_clk->table_div[parent_index].wd.width) - 1;
		div = (val >> auth_clk->table_div[parent_index].shift) & div_mask;
		rate = parent_rate / (div + 1);
	}

	return rate;
}

/*
 * A PLL reports a rate from its dividers even while its output is off, so a
 * rate alone cannot tell whether the source is clocking. A DPLL needs its
 * sub-module enabled and its output gate open (CFG1 bits 31 and 28); the
 * other PLLs use bit 16 of CFG0.
 */
static bool pll_clk_is_running(struct aic_clk_priv *priv, u32 id)
{
	struct aic_clk_tree *tree = priv->tree;
	u32 index, val;

	if (aic_get_clk_info(tree, id, &index) != AIC_CLK_PLL)
		return true;

#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V31)
	if (tree->plls[index].sub_type == AIC_PLL_DPLL) {
		val = readl((uchar *)priv->base + tree->plls[index].gen_reg +
			    DPLL_CFG1_REG_OFFSET);
		return (val & (DPLL_SUB_EN | DPLL_GATING)) ==
		       (DPLL_SUB_EN | DPLL_GATING);
	}
#endif

	val = readl((uchar *)priv->base + tree->plls[index].gen_reg);
	return !!(val & BIT(16));
}

/*
 * Two-level mux. The outer SEL must not move while the sub-mux under it
 * switches, so park on SEL=0 first, then set the sub-mux, then land on the
 * target SEL.
 */
static int auth_clk_set_parent_mux2(struct aic_clk_priv *priv,
				    struct aic_auth_clk *auth_clk,
				    struct clk *parent)
{
	const struct aic_mux_sel *ms = NULL;
	struct clk target = {};
	u32 val, sub = 0;
	ulong rate;
	int i;

	for (i = 0; i < auth_clk->num_mux2 && i < auth_clk->parent_cnt; i++) {
		if (auth_clk->parent[i] == parent->id) {
			ms = &auth_clk->mux2[i];
			break;
		}
	}
	if (!ms)
		return -EPERM;

	val = readl((uchar *)priv->base +  auth_clk->reg);
	if (auth_clk->sub_mux_reg) {
		sub = (readl((uchar *)priv->base +  auth_clk->sub_mux_reg) >>
		       auth_clk->sub_mux_bit) & 1;
	}

	if (((val >> auth_clk->mux_bit) & auth_clk->mux_mask) == ms->sel &&
	    (ms->sub < 0 || (u32)ms->sub == sub))
		return 0;

	/* Landing on a stopped source hangs the CPU on its next fetch. */
	target.dev = parent->dev;
	target.id = parent->id;
	rate = clk_get_rate(&target);
	if ((long)rate <= 0 || !pll_clk_is_running(priv, parent->id)) {
		log_err("auth_clk %x: parent id %lu is not running\n",
			auth_clk->reg, parent->id);
		return -ENOSYS;
	}

	val &= ~(auth_clk->mux_mask << auth_clk->mux_bit);

	if (ms->sub < 0 || (u32)ms->sub == sub) {
		val |= ms->sel << auth_clk->mux_bit;
		auth_clk_write(priv, auth_clk, val);
		return 0;
	}

	/* Park on SEL=0, then move the sub-mux, then land. */
	auth_clk_write(priv, auth_clk, val);

	if (auth_clk->sub_mux_reg) {
		u32 s = readl((uchar *)priv->base +  auth_clk->sub_mux_reg);

		s &= ~BIT(auth_clk->sub_mux_bit);
		s |= (u32)ms->sub << auth_clk->sub_mux_bit;
		writel(s, (uchar *)priv->base +  auth_clk->sub_mux_reg);
	}

	val |= ms->sel << auth_clk->mux_bit;
	if (auth_clk_write(priv, auth_clk, val))
		log_err("auth_clk %x: left parked at SEL=0\n", auth_clk->reg);

	return 0;
}

static int auth_clk_set_parent(struct clk *clk, struct clk *parent, int index)
{
	int i;
	u32 val;
	struct aic_clk_priv *priv = dev_get_priv(clk->dev);
	struct aic_clk_tree *tree = priv->tree;
	struct aic_auth_clk *auth_clk = &tree->auth_clk[index];

	if (auth_clk->mux2)
		return auth_clk_set_parent_mux2(priv, auth_clk, parent);

	val = readl((void *)((long)(uchar *)priv->base +  auth_clk->reg));
	val &= ~(auth_clk->mux_mask << auth_clk->mux_bit);
	for (i = 0; i < auth_clk->parent_cnt; i++) {
		if (auth_clk->parent[i] == parent->id) {
			val |= (i << auth_clk->mux_bit);
			auth_clk_write(priv, auth_clk, val);
			return 0;
		}
	}

	return -EPERM;
}

static ulong rtss_pll_int_get_rate(struct aic_clk_priv *priv)
{
	u32 val, p, m, n;

	if (!priv->cz_base)
		return 0;

	val = readl((uchar *)priv->cz_base + CLK_R_PLL_INT_CFG_REG);
	p = val & 0x1;
	m = (val >> 4) & 0x3;
	n = (val >> 8) & 0xff;

	return 24000000ULL / (p + 1) * (n + 1) / (m + 1);
}

static ulong fixed_parent_clk_parent_rate(struct clk *clk,
					  struct aic_fixed_parent_clk *fp_clk)
{
	struct aic_clk_priv *priv = dev_get_priv(clk->dev);

	if (fp_clk->rtss && fp_clk->parent == CLK_R_PLL_INT)
		return rtss_pll_int_get_rate(priv);

	return artinchip_get_parent_rate(clk, fp_clk->parent);
}

static void *fixed_parent_clk_base(struct aic_clk_priv *priv,
				   struct aic_fixed_parent_clk *fp_clk)
{
	if (!fp_clk->rtss)
		return priv->base;

	return priv->cz_base;
}

static int fixed_parent_clk_enable(struct clk *clk, int index)
{
	u32 val, i;
	void *base;
	struct aic_clk_priv *priv = dev_get_priv(clk->dev);
	struct aic_clk_tree *tree = priv->tree;
	struct aic_fixed_parent_clk *fp_clk = &tree->fixed_parent_clk[index];

	if (!fp_clk->table_gates) {
		log_err("fp_clk %x does not have valid table_gates\n", fp_clk->reg);
		return -EINVAL;
	}

	if (fp_clk->table_gates[0] < 0)
		return 0;

	if (!fp_clk->reg)
		return 0;

	base = fixed_parent_clk_base(priv, fp_clk);
	if (!base)
		return 0;

	val = readl((uchar *)base + fp_clk->reg);

	for (i = 0; i < fp_clk->num_gates; i++) {
		val |= (1 << fp_clk->table_gates[i]);
		writel(val, (uchar *)base + fp_clk->reg);
	}

	return 0;
}

static int fixed_parent_clk_disable(struct clk *clk, int index)
{
	u32 val, i;
	void *base;
	struct aic_clk_priv *priv = dev_get_priv(clk->dev);
	struct aic_clk_tree *tree = priv->tree;
	struct aic_fixed_parent_clk *fp_clk = &tree->fixed_parent_clk[index];

	if (!fp_clk->table_gates) {
		log_err("fp_clk %x does not have valid table_gates\n", fp_clk->reg);
		return -EINVAL;
	}

	if (fp_clk->table_gates[0] < 0)
		return 0;

	if (!fp_clk->reg)
		return 0;

	base = fixed_parent_clk_base(priv, fp_clk);
	if (!base)
		return 0;

	val = readl((uchar *)base + fp_clk->reg);

	for (i = 0; i < fp_clk->num_gates; i++) {
		val &= ~(1 << fp_clk->table_gates[i]);
		writel(val, (uchar *)base + fp_clk->reg);
	}

	return 0;
}

static ulong fixed_parent_clk_get_rate(struct clk *clk, int index)
{
	u32 val, parent_rate, rate, div, div_mask;
	void *base;
	struct aic_clk_priv *priv = dev_get_priv(clk->dev);
	struct aic_clk_tree *tree = priv->tree;
	struct aic_fixed_parent_clk *fp_clk = &tree->fixed_parent_clk[index];

	parent_rate = fixed_parent_clk_parent_rate(clk, fp_clk);

	if (!fp_clk->table_div) {
		log_err("fp_clk %x does not have valid table_div\n", fp_clk->reg);
		return parent_rate;
	}

	if (fp_clk->table_div[0].shift < 0) {
		rate = parent_rate * fp_clk->mult / fp_clk->table_div[0].wd.div;
	} else if (!fp_clk->reg) {
		rate = parent_rate * fp_clk->mult;
	} else {
		base = fixed_parent_clk_base(priv, fp_clk);
		if (!base)
			return 0;
		val = readl((uchar *)base + fp_clk->reg);
		div_mask = (1 << fp_clk->table_div[0].wd.width) - 1;
		div = (val >> fp_clk->table_div[0].shift) & div_mask;
		rate = parent_rate * fp_clk->mult / (div + 1);
	}

	return rate;
}

static ulong fixed_parent_clk_set_rate(struct clk *clk, ulong rate, int index)
{
	u32 val, parent_rate, div, div_mask, div_max;
	void *base;
	struct aic_clk_priv *priv = dev_get_priv(clk->dev);
	struct aic_clk_tree *tree = priv->tree;
	struct aic_fixed_parent_clk *fp_clk = &tree->fixed_parent_clk[index];

	parent_rate = fixed_parent_clk_parent_rate(clk, fp_clk);

	if (!fp_clk->table_div) {
		log_err("fp_clk %x does not have valid table_div\n", fp_clk->reg);
		return parent_rate;
	}

	if (fp_clk->table_div[0].shift < 0)
		return 0;

	if (!fp_clk->reg)
		return 0;

	base = fixed_parent_clk_base(priv, fp_clk);
	if (!base)
		return 0;

	div = DIV_ROUND_CLOSEST(parent_rate * fp_clk->mult, rate);
	div_max = 1 << fp_clk->table_div[0].wd.width;
	if (div > div_max)
		div = div_max;

	val = readl((uchar *)base + fp_clk->reg);
	div_mask = div_max - 1;
	val &= ~(div_mask << fp_clk->table_div[0].shift);
	val |= ((div - 1) << fp_clk->table_div[0].shift);
	writel(val, (uchar *)base + fp_clk->reg);

	return 0;
}

static int multi_parent_clk_enable(struct clk *clk, int index)
{
	u32 val, i;
	struct aic_clk_priv *priv = dev_get_priv(clk->dev);
	struct aic_clk_tree *tree = priv->tree;
	struct aic_multi_parent_clk *mp_clk = &tree->multi_parent_clk[index];

	if (!mp_clk->table_gates) {
		log_err("mp_clk %x does not have valid table_gates\n", mp_clk->reg);
		return 0;
	}

	if (mp_clk->table_gates[0] < 0)
		return 0;

	val = readl((uchar *)priv->base +  mp_clk->reg);

	for (i = 0; i < mp_clk->num_gates; i++) {
		val |= (1 << mp_clk->table_gates[i]);
		writel(val, (uchar *)priv->base +  mp_clk->reg);
	}

	return 0;
}

static int multi_parent_clk_disable(struct clk *clk, int index)
{
	u32 val, i;
	struct aic_clk_priv *priv = dev_get_priv(clk->dev);
	struct aic_clk_tree *tree = priv->tree;
	struct aic_multi_parent_clk *mp_clk = &tree->multi_parent_clk[index];

	if (!mp_clk->table_gates) {
		log_err("mp_clk %x does not have valid table_gates\n", mp_clk->reg);
		return 0;
	}

	if (mp_clk->table_gates[0] < 0)
		return 0;

	val = readl((uchar *)priv->base +  mp_clk->reg);

	for (i = 0; i < mp_clk->num_gates; i++) {
		val &= ~(1 << mp_clk->table_gates[i]);
		writel(val, (uchar *)priv->base +  mp_clk->reg);
	}

	return 0;
}

/* The display sclk sits on FRA1 or FRA2 */
static bool is_disp_pll(u32 id)
{
	return id == CLK_PLL_FRA1 || id == CLK_PLL_FRA2;
}

static ulong multi_parent_clk_set_rate(struct clk *clk, ulong rate, int index)
{
	u32 val, parent_index, parent_rate, div, div_max, div_mask;
	struct aic_clk_priv *priv = dev_get_priv(clk->dev);
	struct aic_clk_tree *tree = priv->tree;
	struct aic_multi_parent_clk *mp_clk = &tree->multi_parent_clk[index];

	if (!mp_clk->table_div) {
		log_err("mp_clk1 %x does not have valid table_div\n", mp_clk->reg);
		return -EINVAL;
	}

	val = readl((uchar *)priv->base +  mp_clk->reg);

	parent_index = (val >> mp_clk->mux_bit) & mp_clk->mux_mask;
	if (parent_index >= mp_clk->parent_cnt) {
		log_err("mp_clk %x get invalid parent index\n", mp_clk->reg);
		return -EINVAL;
	}

	if (mp_clk->parent_cnt != mp_clk->num_div) {
		log_err("mp_clk %x parent number is not equal to divider number!\n", mp_clk->reg);
		return -EINVAL;
	}

	if (mp_clk->table_div[parent_index].shift < 0)
		return 0;

	div_max = 1 << mp_clk->table_div[parent_index].wd.width;
	parent_rate = artinchip_get_parent_rate(clk, mp_clk->parent[parent_index]);

	if (rate && parent_rate % rate &&
	    is_disp_pll(mp_clk->parent[parent_index])) {
		struct clk parent = { .id = mp_clk->parent[parent_index],
				      .dev = clk->dev };
		ulong want;
		u32 i;

		for (i = 1; i <= div_max; i++) {
			want = (ulong)rate * i;
			if (clk_round_rate(&parent, want) == want) {
				clk_set_rate(&parent, want);
				parent_rate = want;
				break;
			}
		}
	}

	try_best_divider(rate, parent_rate, div_max, &div);
	div_mask = div_max - 1;

	val &= ~(div_mask << mp_clk->table_div[parent_index].shift);
	val |= (div - 1) << mp_clk->table_div[parent_index].shift;
	writel(val, (uchar *)priv->base +  mp_clk->reg);

	return 0;
}

static ulong multi_parent_clk_get_rate(struct clk *clk, int index)
{
	u32 val, parent_index, parent_rate, rate, div, div_mask;
	struct aic_clk_priv *priv = dev_get_priv(clk->dev);
	struct aic_clk_tree *tree = priv->tree;
	struct aic_multi_parent_clk *mp_clk = &tree->multi_parent_clk[index];

	if (!mp_clk->table_div) {
		log_err("mp_clk2 %x does not have valid table_div\n", mp_clk->reg);
		return -EINVAL;
	}

	val = readl((uchar *)priv->base +  mp_clk->reg);

	parent_index = (val >> mp_clk->mux_bit) & mp_clk->mux_mask;
	if (parent_index >= mp_clk->parent_cnt) {
		log_err("mp_clk %x get invalid parent index\n", mp_clk->reg);
		return -EINVAL;
	}

	if (mp_clk->parent_cnt != mp_clk->num_div) {
		log_err("mp_clk %x parent number is not equal to divider number!\n", mp_clk->reg);
		return -EINVAL;
	}

	parent_rate = artinchip_get_parent_rate(clk, mp_clk->parent[parent_index]);

	if (mp_clk->table_div[parent_index].shift < 0) {
		rate = parent_rate / mp_clk->table_div[parent_index].wd.div;
	} else {
		div_mask = (1 << mp_clk->table_div[parent_index].wd.width) - 1;
		div = (val >> mp_clk->table_div[parent_index].shift) & div_mask;
		rate = parent_rate / (div + 1);
	}

	return rate;
}

static int multi_parent_clk_set_parent(struct clk *clk, struct clk *parent, int index)
{
	int i;
	u32 val;
	struct aic_clk_priv *priv = dev_get_priv(clk->dev);
	struct aic_clk_tree *tree = priv->tree;
	struct aic_multi_parent_clk *mp_clk = &tree->multi_parent_clk[index];

	val = readl((void *)((long)(uchar *)priv->base +  mp_clk->reg));
	val &= ~(mp_clk->mux_mask << mp_clk->mux_bit);
	for (i = 0; i < mp_clk->parent_cnt; i++) {
		if (mp_clk->parent[i] == parent->id) {
			val |= (i << mp_clk->mux_bit);
			writel(val, (uchar *)priv->base +  mp_clk->reg);
			return 0;
		}
	}

	return -EPERM;
}

static struct aic_clk_ops aic_clk_type_ops[] = {
	/* ops handle for fixed rate clocks */
	{
		.get_rate = fixed_rate_clk_get_rate,
	},

	/* ops handle for pll clocks */
	{
		.enable = pll_clk_enable,
		.disable = pll_clk_disable,
		.get_rate = pll_clk_get_rate,
		.set_rate = pll_clk_set_rate,
		.round_rate = pll_clk_round_rate,
	},

	/* ops handle for fixed_parent_clk clocks */
	{
		.enable = fixed_parent_clk_enable,
		.disable = fixed_parent_clk_disable,
		.get_rate = fixed_parent_clk_get_rate,
		.set_rate = fixed_parent_clk_set_rate,
	},

	/* ops handle for multi_parent_clk clocks */
	{
		.enable = multi_parent_clk_enable,
		.disable = multi_parent_clk_disable,
		.set_rate = multi_parent_clk_set_rate,
		.get_rate = multi_parent_clk_get_rate,
		.set_parent = multi_parent_clk_set_parent,
	},

	/* ops handle for auth_clk clocks */
	{
		.enable = auth_clk_enable,
		.disable = auth_clk_disable,
		.set_rate = auth_clk_set_rate,
		.get_rate = auth_clk_get_rate,
		.set_parent = auth_clk_set_parent,
	},
};

static ulong artinchip_clk_get_rate(struct clk *clk)
{
	u32 index;
	enum aic_clk_type type;

	struct aic_clk_priv *priv = dev_get_priv(clk->dev);

	type = aic_get_clk_info(priv->tree, clk->id, &index);
	if (type != AIC_CLK_UNKNOWN && aic_clk_type_ops[type].get_rate)
		return aic_clk_type_ops[type].get_rate(clk, index);

	return 0;
}

static ulong artinchip_clk_set_rate(struct clk *clk, ulong rate)
{
	u32 index;
	enum aic_clk_type type;
	struct aic_clk_priv *priv = dev_get_priv(clk->dev);

	type = aic_get_clk_info(priv->tree, clk->id, &index);
	if (type != AIC_CLK_UNKNOWN && aic_clk_type_ops[type].set_rate)
		return aic_clk_type_ops[type].set_rate(clk, rate, index);

	return 0;
}

static int artinchip_clk_set_parent(struct clk *clk, struct clk *parent)
{
	u32 index;
	enum aic_clk_type type;

	struct aic_clk_priv *priv = dev_get_priv(clk->dev);

	type = aic_get_clk_info(priv->tree, clk->id, &index);
	if (type != AIC_CLK_UNKNOWN && aic_clk_type_ops[type].set_parent)
		return aic_clk_type_ops[type].set_parent(clk, parent, index);

	return 0;
}

static int artinchip_clk_enable(struct clk *clk)
{
	u32 index;
	enum aic_clk_type type;

	struct aic_clk_priv *priv = dev_get_priv(clk->dev);

	type = aic_get_clk_info(priv->tree, clk->id, &index);
	if (type != AIC_CLK_UNKNOWN && aic_clk_type_ops[type].enable)
		return aic_clk_type_ops[type].enable(clk, index);

	return 0;
}

static int artinchip_clk_disable(struct clk *clk)
{
	u32 index;
	enum aic_clk_type type;
	struct aic_clk_priv *priv = dev_get_priv(clk->dev);

	type = aic_get_clk_info(priv->tree, clk->id, &index);
	if (type != AIC_CLK_UNKNOWN && aic_clk_type_ops[type].disable)
		return aic_clk_type_ops[type].disable(clk, index);

	return 0;
}

static ulong artinchip_clk_round_rate(struct clk *clk, ulong rate)
{
	u32 index;
	enum aic_clk_type type;
	struct aic_clk_priv *priv = dev_get_priv(clk->dev);

	type = aic_get_clk_info(priv->tree, clk->id, &index);
	if (type != AIC_CLK_UNKNOWN && aic_clk_type_ops[type].round_rate)
		return aic_clk_type_ops[type].round_rate(clk, rate, index);

	return 0;
}

const struct clk_ops artinchip_clk_ops = {
	.get_rate   = artinchip_clk_get_rate,
	.set_rate   = artinchip_clk_set_rate,
	.set_parent = artinchip_clk_set_parent,
	.enable     = artinchip_clk_enable,
	.disable    = artinchip_clk_disable,
	.round_rate = artinchip_clk_round_rate,
};

int aic_clk_common_init(struct udevice *dev, struct aic_clk_tree *tree)
{
	struct aic_clk_priv *priv = dev_get_priv(dev);

	priv->base = dev_read_addr_ptr(dev);
	if (!priv->base)
		return -ENOENT;

	priv->tree = tree;

	return 0;
}
