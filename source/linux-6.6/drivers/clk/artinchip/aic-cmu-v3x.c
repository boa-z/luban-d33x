// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 * Authors:  	weihui.xu <weihui.xu@artinchip.com>
 *
 * CMU v3.x probe and clock registration.
 * Table data lives in version-specific files:
 *   - aic-cmu-v30-tables.c  (V30 / V31)
 *   - aic-cmu-v34-tables.c  (V34)
 */

#include <linux/clk.h>
#include <linux/clkdev.h>
#include <linux/clk-provider.h>
#include <linux/err.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/types.h>
#include <linux/syscore_ops.h>
#include "aic-cmu-v3x.h"

#ifdef CONFIG_CLK_ARTINCHIP_V34
#include <dt-bindings/clock/artinchip,aic-cmu-v34.h>
#include <dt-bindings/reset/artinchip,aic-reset-v34.h>
#else
#include <dt-bindings/clock/artinchip,aic-cmu-v30.h>
#include <dt-bindings/reset/artinchip,aic-reset-v30.h>
#endif

static struct clk_hw **hws;
static struct clk_hw_onecell_data *clk_hw_data;

static int aic_clk_suspend(void)
{
	return clk_save_context();
}

static void aic_clk_resume(void)
{
	clk_restore_context();
}

static struct syscore_ops aic_clk_syscore_ops = {
	.suspend = aic_clk_suspend,
	.resume = aic_clk_resume,
};

/* ---- PLL working mode selection from DTS ---- */

static const char *aic_pll_type_name(enum aic_pll_type type)
{
	switch (type) {
	case AIC_PLL_INT:
		return "int";
	case AIC_PLL_FRA:
		return "fra";
	case AIC_PLL_SDM:
		return "sdm";
	default:
		return "unknown";
	}
}

/*
 * aic,pll-modes = <id mode>, ...;  mode: AIC_PLL_MODE_FRA / AIC_PLL_MODE_SDM
 *
 * The type is only read while a PLL is being registered, so overriding it
 * here is the same as writing another mode into the table row.
 */
static void aic_pll_apply_dt_mode(struct device_node *np,
				  struct pll_clk_cfg *cfg)
{
	enum aic_pll_type type;
	int n, cnt;
	u32 id, mode;

	cnt = of_property_count_u32_elems(np, "aic,pll-modes");
	for (n = 0; n + 1 < cnt; n += 2) {
		if (of_property_read_u32_index(np, "aic,pll-modes", n, &id) ||
		    of_property_read_u32_index(np, "aic,pll-modes", n + 1,
					       &mode))
			return;

		if (id != cfg->id)
			continue;

		if (mode == AIC_PLL_MODE_FRA)
			type = AIC_PLL_FRA;
		else if (mode == AIC_PLL_MODE_SDM)
			type = AIC_PLL_SDM;
		else {
			pr_err("%pOF: pll %s: invalid mode %u\n",
			       np, cfg->name, mode);
			return;
		}

		/*
		 * PLL_INT rows keep both offsets at 0, and mapping base + 0
		 * would corrupt unrelated CMU registers.
		 */
		if ((type == AIC_PLL_FRA &&
		     (!cfg->offset_fra || !cfg->offset_sdm)) ||
		    (type == AIC_PLL_SDM && !cfg->offset_sdm)) {
			pr_err("%pOF: pll %s: no %s registers\n", np,
			       cfg->name, aic_pll_type_name(type));
			return;
		}

		if (cfg->type != type) {
			pr_info("%pOF: pll %s: type %s -> %s\n", np, cfg->name,
				aic_pll_type_name(cfg->type),
				aic_pll_type_name(type));
			cfg->type = type;
		}

		return;
	}
}

/* Report aic,pll-modes entries that would silently match no PLL. */
static void aic_pll_check_dt_mode_ids(struct device_node *np)
{
	int i, n, cnt;
	u32 id;

	cnt = of_property_count_u32_elems(np, "aic,pll-modes");
	if (cnt % 2)
		pr_err("%pOF: aic,pll-modes expects <id mode> pairs\n", np);

	for (n = 0; n + 1 < cnt; n += 2) {
		if (of_property_read_u32_index(np, "aic,pll-modes", n, &id))
			return;

		for (i = 0; i < aic_pll_cfg_num; i++) {
			if (aic_pll_cfg[i].id == id)
				break;
		}

		if (i == aic_pll_cfg_num)
			pr_err("%pOF: aic,pll-modes: no pll with id %u\n",
			       np, id);
	}
}

static void __init aic_clocks_init(struct device_node *np)
{
	const struct fixed_parent_clk_cfg *fpcfg;
	const struct multi_parent_clk_cfg *mpcfg;
	const struct auth_clk_cfg *authcfg;
	const struct dpll_clk_cfg *dpllcfg;
	const struct disp_clk_cfg *dispcfg;
	void __iomem *reg_base;
#ifdef CONFIG_CLK_ARTINCHIP_CROSS_ZONE
	const struct pll_clk_cfg *pllcfg;
	void __iomem *cz_reg_base;
#endif
	int i;

	clk_hw_data = kzalloc(struct_size(clk_hw_data, hws, AIC_CLK_END),
				  GFP_KERNEL);
	if (WARN_ON(!clk_hw_data))
		return;

	clk_hw_data->num = AIC_CLK_END;
	hws = clk_hw_data->hws;

	reg_base = of_iomap(np, 0);
	if (!reg_base) {
		pr_err("%s: could not map ccu region\n", __func__);
		return;
	}

	/* Register fixed source clocks */
	hws[CLK_24M] = __clk_get_hw(of_clk_get_by_name(np, "clk_24m"));
	hws[CLK_32K] = __clk_get_hw(of_clk_get_by_name(np, "clk_32k"));

	/* Register PLL */
	aic_pll_check_dt_mode_ids(np);
	for (i = 0; i < aic_pll_cfg_num; i++) {
		/* Stack copy: aic_clk_hw_pll() reads cfg only while registering */
		struct pll_clk_cfg cfg = aic_pll_cfg[i];

		aic_pll_apply_dt_mode(np, &cfg);
		hws[cfg.id] = cfg.func(reg_base, &cfg);
	}

	for (i = 0; i < aic_dpll_cfg_num; i++) {
		dpllcfg = &aic_dpll_cfg[i];
		hws[dpllcfg->id] = dpllcfg->func(reg_base, dpllcfg);
	}

	/* Register clock that has fixed parent */
	for (i = 0; i < aic_fixed_parent_clk_cfg_num; i++) {
		fpcfg = &aic_fixed_parent_clk_cfg[i];
		hws[fpcfg->id] = fpcfg->func(reg_base, fpcfg);
	}

	/* Register clock that has multi-parent */
	for (i = 0; i < aic_multi_parent_clk_cfg_num; i++) {
		mpcfg = &aic_multi_parent_clk_cfg[i];
		hws[mpcfg->id] = mpcfg->func(reg_base, mpcfg);
	}

	/* Register cpu clock */
	for (i = 0; i < aic_auth_clk_cfg_num; i++) {
		authcfg = &aic_auth_clk_cfg[i];
		hws[authcfg->id] = authcfg->func(reg_base, authcfg);
	}

	/* Register display modules clock */
	for (i = 0; i < aic_clk_disp_mod_cfg_num; i++) {
		dispcfg = &aic_clk_disp_mod_cfg[i];
		hws[dispcfg->id] = dispcfg->func(reg_base, dispcfg);
	}

#ifdef CONFIG_CLK_ARTINCHIP_CROSS_ZONE
	/* cross zone clock (RTSS - PRCM Real-Time sub-system) */
	cz_reg_base = of_iomap(np, 1);
	if (!cz_reg_base) {
		pr_err("%s: could not map cz region\n", __func__);
		return;
	}

	for (i = 0; i < aic_rtss_pll_cfg_num; i++) {
		pllcfg = &aic_rtss_pll_cfg[i];
		hws[pllcfg->id] = pllcfg->func(cz_reg_base, pllcfg);
	}

	/* Register Real_Time system clock that has fixed parent */
	for (i = 0; i < aic_rtss_fixed_parent_clk_cfg_num; i++) {
		fpcfg = &aic_rtss_fixed_parent_clk_cfg[i];
		hws[fpcfg->id] = fpcfg->func(cz_reg_base, fpcfg);
	}

	for (i = 0; i < aic_rtss_auth_clk_cfg_num; i++) {
		authcfg = &aic_rtss_auth_clk_cfg[i];
		hws[authcfg->id] = authcfg->func(cz_reg_base, authcfg);
	}
#endif

	/* add clock provider */
	of_clk_add_hw_provider(np, of_clk_hw_onecell_get, clk_hw_data);

	/* prepare and enable cpu and bus clock */
	clk_prepare_enable(hws[CLK_CPU0]->clk);
#ifdef CLK_CPU1
	clk_prepare_enable(hws[CLK_CPU1]->clk);
#endif
	clk_prepare_enable(hws[CLK_AHB]->clk);
	clk_prepare_enable(hws[CLK_APB]->clk);
#ifdef CLK_AXI0
	clk_prepare_enable(hws[CLK_AXI0]->clk);
#endif
#ifdef CLK_AXI
	clk_prepare_enable(hws[CLK_AXI]->clk);
#endif
#ifndef CONFIG_CLK_ARTINCHIP_V30
	clk_prepare_enable(hws[CLK_AXI1]->clk);
#endif

	register_syscore_ops(&aic_clk_syscore_ops);
	/* reset driver initialization */
	aic_reset_init();
}

#ifdef CONFIG_CLK_ARTINCHIP_V34
CLK_OF_DECLARE(aic, "artinchip,aic-cmu-v3.4", aic_clocks_init);
#elif defined(CONFIG_CLK_ARTINCHIP_V30)
CLK_OF_DECLARE(aic, "artinchip,aic-cmu-v3.0", aic_clocks_init);
#else
CLK_OF_DECLARE(aic, "artinchip,aic-cmu-v3.1", aic_clocks_init);
#endif
