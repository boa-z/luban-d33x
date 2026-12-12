// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 * Authors:  Zixuan Zhou <zixuan.zhou@artinchip.com>
 */

#include <common.h>
#include <display.h>
#include <dm.h>
#include <dm/of_access.h>
#include <clk.h>
#include <generic-phy.h>
#include <reset.h>
#include <mapmem.h>
#include <fdtdec.h>
#include <linux/io.h>
#include <linux/ioport.h>
#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V3x)
#include <dt-bindings/clock/artinchip,aic-cmu-v30.h>
#endif
#include "artinchip_lvds_reg.h"
#include "artinchip_reg_util.h"
#include "artinchip_com.h"

DECLARE_GLOBAL_DATA_PTR;

#define LVDS_PHYS_CTL		0x440
#define LVDS_PHY0_SEL		BIT(0)
#define LVDS_PHY1_SEL		BIT(16)

/* SYSCFG is a SoC level module, its base address is fixed */
#define SYSCFG_BASE		0x18000000
#define SYSCFG_SIZE		0x1000

struct aic_lvds_priv {
	/* di_funcs must be the first member */
	struct di_funcs funcs;
	struct udevice *dev;
	void __iomem *regs;
	void __iomem *syscfg;
	int id;
	struct panel_lvds *lvds;
	struct reset_ctl reset;
	struct clk mclk;
	struct clk sclk;
	struct clk pclk;
	ulong sclk_rate;
	ulong pix_rate;
	u32 sync_ctrl;
	struct lvds_info info;
	struct phy phy;
};
static struct aic_lvds_priv *g_aic_lvds_priv;

/*TODO: static function begin*/

static struct aic_lvds_priv *aic_lvds_request_drvdata(void)
{
	return g_aic_lvds_priv;
}

static void aic_lvds_release_drvdata(void)
{

}

static void lvds_0_lanes(struct aic_lvds_priv *priv, u32 value)
{
	reg_write(priv->regs + LVDS_0_SWAP, value);
}

static void lvds_1_lanes(struct aic_lvds_priv *priv, u32 value)
{
	reg_write(priv->regs + LVDS_1_SWAP, value);
}

static void lvds_0_pol(struct aic_lvds_priv *priv, u32 value)
{
	reg_write(priv->regs + LVDS_0_POL_CTL, value);
}

static void lvds_1_pol(struct aic_lvds_priv *priv, u32 value)
{
	reg_write(priv->regs + LVDS_1_POL_CTL, value);
}

static void lvds_phy_0_init(struct aic_lvds_priv *priv, u32 value)
{
	reg_write(priv->regs + LVDS_0_PHY_CTL, value);
}

static void lvds_phy_1_init(struct aic_lvds_priv *priv, u32 value)
{
	reg_write(priv->regs + LVDS_1_PHY_CTL, value);
}

static void lvds_get_option_config(ofnode np, const char *name, u32 *data)
{
	int i, ret;

	for (i = 0; i < 2; i++) {
		ret = ofnode_read_u32_index(np, name, i, data + i);
		if (ret)
			*(data + i) = 0x0;
	}
}

static int lvds_parse_dt(struct udevice *dev)
{
	struct aic_lvds_priv *priv = dev_get_priv(dev);
	ofnode np = dev_ofnode(dev);

	if (ofnode_read_u32(np, "sync-ctrl", &priv->sync_ctrl))
		priv->sync_ctrl = 1;

	if (ofnode_read_u32(np, "link-swap", &priv->info.link_swap))
		priv->info.link_swap = 0;

	lvds_get_option_config(np, "pols", priv->info.pols);
	lvds_get_option_config(np, "lanes", priv->info.lanes);
	lvds_get_option_config(np, "pctrl", priv->info.phys);
	return 0;
}

static int lvds_clk_enable(void)
{
	struct aic_lvds_priv *priv = aic_lvds_request_drvdata();
	int ret = 0;

	if (priv->sclk_rate) {
		ret = clk_set_rate(&priv->sclk, priv->sclk_rate);
		if (ret)
			debug("Failed to set LVDS sclk rate %ld\n",
							priv->sclk_rate);

		if (priv->pix_rate) {
			ret = clk_set_rate(&priv->pclk, priv->pix_rate);
			if (ret)
				debug("Failed to set LVDS pixclk %ld\n",
							priv->pix_rate);
		}

		ret = clk_enable(&priv->sclk);
		if (ret)
			debug("Couldn't enable sclk\n");

		ret = clk_enable(&priv->pclk);
		if (ret)
			debug("Couldn't enable pclk\n");
	} else {
		debug("Use the default clock rate %ld\n",
						clk_get_rate(&priv->sclk));
	}

	ret = reset_deassert(&priv->reset);
	if (ret) {
		debug("Couldn't deassert\n");
		aic_lvds_release_drvdata();
		return ret;
	}

	ret = clk_enable(&priv->mclk);
	if (ret) {
		debug("Couldn't enable mclk\n");
		aic_lvds_release_drvdata();
		return ret;
	}

	aic_lvds_release_drvdata();
	return 0;
}

static void
lvds_set_mode(struct aic_lvds_priv *priv, struct panel_lvds *lvds)
{
	reg_set_bits(priv->regs + LVDS_CTL, LVDS_CTL_MODE_MASK,
			 LVDS_CTL_MODE(lvds->mode));
	reg_set_bits(priv->regs + LVDS_CTL, LVDS_CTL_LINK_MASK,
			 LVDS_CTL_LINK(lvds->link_mode));
}

static void
lvds_set_option_config(struct aic_lvds_priv *priv, struct panel_lvds *lvds)
{
	reg_set_bits(priv->regs + LVDS_CTL, LVDS_CTL_SYNC_MODE_MASK,
			 LVDS_CTL_SYNC_MODE_EN(priv->sync_ctrl));
	reg_set_bits(priv->regs + LVDS_CTL, LVDS_CTL_SWAP_MASK,
			 LVDS_CTL_SWAP_EN(priv->info.link_swap));

	lvds_0_lanes(priv, priv->info.lanes[0]);
	lvds_1_lanes(priv, priv->info.lanes[1]);

	lvds_0_pol(priv, priv->info.pols[0]);
	lvds_1_pol(priv, priv->info.pols[1]);

	lvds_phy_0_init(priv, priv->info.phys[0]);
	lvds_phy_1_init(priv, priv->info.phys[1]);
}

static void lvds_set_phys(struct aic_lvds_priv *priv)
{
	u32 value = 0;
	struct panel_lvds *lvds = priv->lvds;
#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V3x)
	struct clk syscfg_clk;
#endif

	/* LVDS TX0 needs no SYSCFG mux; TX1+ do */
	if (!priv->syscfg || priv->id <= 0 || !lvds)
		return;

#if CONFIG_IS_ENABLED(CLK_ARTINCHIP_V3x)
	syscfg_clk.id = CLK_SYSCFG;
	syscfg_clk.dev = priv->mclk.dev;
	clk_enable(&syscfg_clk);
#endif

	if (lvds->link_mode == SINGLE_LINK0)
		value |= LVDS_PHY0_SEL;
	else if (lvds->link_mode == SINGLE_LINK1)
		value |= LVDS_PHY1_SEL;
	else
		value |= LVDS_PHY0_SEL | LVDS_PHY1_SEL;

	writel(value, priv->syscfg + LVDS_PHYS_CTL);
}

static int lvds_enable(void)
{
	struct aic_lvds_priv *priv = aic_lvds_request_drvdata();
	struct panel_lvds *lvds = priv->lvds;
	struct phy_configure_opts_lvds opts;
	int ret;

	ret = generic_phy_init(&priv->phy);
	if (ret) {
		pr_err("Couldn't init LVDS PHY: %d\n", ret);
		return ret;
	}

	opts.polarity = priv->info.pols[lvds->link_mode == SINGLE_LINK0 ? 0 : 1];
	opts.mode = lvds->mode;
	ret = generic_phy_configure(&priv->phy, &opts);
	if (ret) {
		pr_err("Couldn't configure LVDS PHY: %d\n", ret);
		return ret;
	}

	ret = generic_phy_power_on(&priv->phy);
	if (ret) {
		pr_err("Couldn't power on LVDS PHY: %d\n", ret);
		return ret;
	}

	lvds_set_mode(priv, lvds);
	lvds_set_phys(priv);
	lvds_set_option_config(priv, lvds);

	reg_set_bit(priv->regs + LVDS_CTL, LVDS_CTL_EN);
	aic_lvds_release_drvdata();
	return 0;
}

static int lvds_pixclk2mclk(ulong pixclk)
{
	s32 ret = 0;
	struct aic_lvds_priv *priv = aic_lvds_request_drvdata();
	struct panel_lvds *lvds = priv->lvds;

	debug("Current pix-clk is %ld\n", pixclk);
	priv->pix_rate = pixclk;
	if (lvds->link_mode != DUAL_LINK)
		priv->sclk_rate = pixclk * 7;
	else
		priv->sclk_rate = pixclk * 3 + (pixclk >> 1); // * 3.5

	aic_lvds_release_drvdata();
	return ret;
}

static int lvds_attach_panel(struct aic_panel *panel)
{
	struct aic_lvds_priv *priv = aic_lvds_request_drvdata();

	priv->lvds = panel->lvds;
	return 0;
}

/* lvds0 and lvds1 both probe into g_aic_lvds_priv; point it at @self */
static s32 lvds_select(struct di_funcs *self)
{
	g_aic_lvds_priv = container_of(self, struct aic_lvds_priv, funcs);
	return 0;
}

static int init_module_funcs(struct udevice *dev)
{
	struct aic_lvds_priv *priv = dev_get_priv(dev);

	priv->funcs.clk_enable = lvds_clk_enable;
	priv->funcs.enable = lvds_enable;
	priv->funcs.attach_panel = lvds_attach_panel;
	priv->funcs.pixclk2mclk = lvds_pixclk2mclk;
	priv->funcs.select = lvds_select;
	return 0;
}

static int lvds_probe(struct udevice *dev)
{
	struct aic_lvds_priv *priv = dev_get_priv(dev);
	u32 phandle;
	ofnode syscfg_np;
	fdt_addr_t syscfg_addr;
	int ret;

	priv->dev = dev;
	g_aic_lvds_priv = priv;

	priv->regs = (void *)dev_read_addr(dev);
	if (IS_ERR(priv->regs))
		return PTR_ERR(priv->regs);

	{
		ofnode node = dev_ofnode(dev);

		if (ofnode_is_np(node)) {
			ret = of_alias_get_id(ofnode_to_np(node), "lvds");
			if (ret >= 0) {
				priv->id = ret;
				ret = 0;
			}
		} else {
			ret = fdtdec_get_alias_seq(gd->fdt_blob, "lvds",
						   ofnode_to_offset(node),
						   &priv->id);
		}
	}
	if (ret) {
		fdt_addr_t base = dev_read_addr(dev);

		/*FIX ME*/
		/* Fallback: second LVDS TX base needs SYSCFG PHY mux */
		if (base == 0x18811000)
			priv->id = 1;
		else
			priv->id = 0;
	}

	if (!dev_read_u32(dev, "aic,syscfg", &phandle)) {
		syscfg_np = ofnode_get_by_phandle(phandle);
		if (ofnode_valid(syscfg_np)) {
			syscfg_addr = ofnode_get_addr(syscfg_np);
			if (syscfg_addr != FDT_ADDR_T_NONE)
				priv->syscfg = map_sysmem(syscfg_addr, 0x1000);
		}
	}

	/* dt-spl.dtb has no syscfg node, the phandle can't be resolved in SPL */
	if (!priv->syscfg)
		priv->syscfg = ioremap(SYSCFG_BASE, SYSCFG_SIZE);

	ret = clk_get_by_name(dev, "lvds0", &priv->mclk);
	if (ret)
		ret = clk_get_by_name(dev, "lvds", &priv->mclk);
	if (ret) {
		debug("Couldn't get lvds clock\n");
		return ret;
	}

	ret = clk_get_by_name(dev, "sclk", &priv->sclk);
	if (ret) {
		debug("Couldn't get sclk clock\n");
		return ret;
	}

	ret = clk_get_by_name(dev, "pix", &priv->pclk);
	if (ret) {
		debug("Couldn't get pix clock\n");
		return ret;
	}

	ret = reset_get_by_name(dev, "lvds0", &priv->reset);
	if (ret)
		ret = reset_get_by_name(dev, "lvds", &priv->reset);
	if (ret) {
		debug("Couldn't get reset\n");
		return ret;
	}

	ret = lvds_parse_dt(dev);
	if (ret)
		return ret;

	ret = generic_phy_get_by_name(dev, "phy", &priv->phy);
	if (ret) {
		debug("Couldn't get LVDS PHY: %d\n", ret);
		return ret;
	}

	init_module_funcs(dev);
	return 0;
}

static const struct udevice_id lvds_match_ids[] = {
	{.compatible = "artinchip,aic-lvds-v2.0"},
	{ /* sentinel*/ },
};

U_BOOT_DRIVER(disp_lvds) = {
	.name      = "disp_lvds",
	.id        = UCLASS_DISPLAY,
	.of_match  = lvds_match_ids,
	.probe     = lvds_probe,
	.priv_auto = sizeof(struct aic_lvds_priv),
};
