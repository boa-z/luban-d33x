// SPDX-License-Identifier: GPL-2.0+
/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 * Authors:  Zixuan Zhou <zixuan.zhou@artinchip.com>
 */

#include <common.h>
#include <display.h>
#include <dm.h>
#include <clk.h>
#include <reset.h>
#include <linux/io.h>
#include <linux/ioport.h>

#include "artinchip_reg_util.h"
#include "artinchip_com.h"
#include "artinchip_tve.h"
#include "panel/panel_com.h"

struct tve_mode_mapping {
	const char *str;
	enum tve_mode mode;
};

struct tve_format_mapping {
	const char *str;
	enum tve_format format;
};

static const struct tve_mode_mapping tve_mode_map[] = {
	{"ntsc-m", TVE_NTSC_M},
	{"pal", TVE_PAL},
	{"ntsc-960", TVE_NTSC_960H},
	{"pal-960", TVE_PAL_960H},
	{"720p-25", TVE_720P_25},
	{"720p-30", TVE_720P_30},
	{"720p-50", TVE_720P_50},
	{"720p-59", TVE_720P_59},
	{"720p-60", TVE_720P_60},
	{"1080p-24", TVE_1080P_24},
	{"1080p-25", TVE_1080P_25},
	{"1080p-29", TVE_1080P_29},
	{"1080p-30", TVE_1080P_30},
	{"960p-30", TVE_960P_30},
	{"1440p-25", TVE_1440P_25},
	{"1440p-30", TVE_1440P_30},
	{"1980p-12-5", TVE_1980P_12_5},
	{"1980p-20", TVE_1980P_20},
	{"2160p-15", TVE_2160P_15},
};

static const struct tve_format_mapping tve_format_map[] = {
	{"ntsc-pal", NTSC_PAL},
	{"hd-a", HD_A},
	{"hd-c", HD_C},
	{"hd-t", HD_T},
};

int tve_mode_from_string(const char *str)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(tve_mode_map); i++) {
		if (!strcmp(str, tve_mode_map[i].str))
			return tve_mode_map[i].mode;
	}

	pr_err("Invalid tve mode: %s\n", str);
	return TVE_NTSC_M;
}

int tve_format_from_string(const char *str)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(tve_format_map); i++) {
		if (!strcmp(str, tve_format_map[i].str))
			return tve_format_map[i].format;
	}

	pr_err("Invalid tve format: %s\n", str);
	return NTSC_PAL;
}

struct tve_option {
	enum tve_mode mode;
	enum tve_format format;
	bool tve_auto_en;
};

struct aic_tve_priv {
	/* di_funcs must be the first member */
	struct di_funcs funcs;
	struct udevice *dev;
	void __iomem *regs;
	struct reset_ctl reset;
	struct clk mclk;
	struct clk sclk;
	struct clk pclk;
	struct clk hd_clk;
	bool hd_clk_on;
	ulong sclk_rate;
	ulong pix_rate;
	struct aic_panel *panel;
	struct tve_option option;

	struct panel_priv builtin_panel;
	struct fb_videomode builtin_vm;
};

static struct aic_tve_priv *g_aic_tve_priv;

static struct aic_tve_priv *aic_tve_request_drvdata(void)
{
	return g_aic_tve_priv;
}

static void aic_tve_release_drvdata(void)
{
}

static void tve_set_mode(struct aic_tve_priv *priv, u32 value)
{
	reg_set_bits(priv->regs + TVE_CTL1,
		     TVE_CTL1_MODE_MASK, TVE_CTL1_MODE(value));
}

static void tve_set_format(struct aic_tve_priv *priv, u32 value)
{
	reg_set_bits(priv->regs + TVE_CTL2,
		     TVE_CTL2_FORMAT_MASK, TVE_CTL2_FORMAT(value));
}

static void tve_set_auto_load(struct aic_tve_priv *priv, bool enable)
{
	if (enable)
		reg_set_bit(priv->regs + TVE_CTL2, TVE_CTL2_AUTO_EN);
	else
		reg_clr_bit(priv->regs + TVE_CTL2, TVE_CTL2_AUTO_EN);
}

static void tve_apply_analog(struct aic_tve_priv *priv,
			     struct fb_videomode *vm)
{
	enum tve_mode mode = priv->option.mode;
	enum tve_format format = priv->option.format;
	u32 htotal = vm->xres + vm->left_margin + vm->right_margin +
		     vm->hsync_len;

	reg_clr_bit(priv->regs + TVE_CTL1, TVE_CTL1_BIST);

	reg_write(priv->regs + TVE_SYNC_SCALING_ADDR, TVE_SYNC_SCALING_CVBS);
	reg_write(priv->regs + TVE_BURST_AMP_ADDR, TVE_BURST_AMP_CVBS);

	if (format != NTSC_PAL) {
		u32 ana = TVE_ANA_CTRL_HD;
		u32 fsc = TVE_FSC_SEED_HD;

		reg_write(priv->regs + TVE_Y_SCALING_ADDR, TVE_Y_SCALING_HD);
		reg_write(priv->regs + TVE_Cb_SCALING_ADDR, TVE_CB_SCALING_HD);
		reg_write(priv->regs + TVE_Cr_SCALING_ADDR, TVE_CR_SCALING_HD);
		reg_write(priv->regs + TVE_H_PHASE_ADDR, 0);

		if (format == HD_C) {
			reg_write(priv->regs + TVE_V_PHASE_ADDR, TVE_CVI_V_PHASE);
			reg_write(priv->regs + TVE_V_BLANK1_START_ADDR,
				  TVE_CVI_V_BLANK_START);
			reg_write(priv->regs + TVE_V_BLANK2_START_ADDR,
				  TVE_CVI_V_BLANK_START);
			reg_write(priv->regs + TVE_UV_SCALING_ADDR,
				  TVE_CVI_UV_SCALING);
			reg_write(priv->regs + TVE_BURST_AMP_ADDR,
				  TVE_CVI_BURST_AMP);
			fsc = TVE_CVI_FSC_SEED;
		} else if (format == HD_A &&
			   (mode == TVE_720P_25 || mode == TVE_720P_30)) {
			/* AHD 720p reuses the CB scaling value for Cr */
			reg_write(priv->regs + TVE_Cr_SCALING_ADDR,
				  TVE_720P_AHD_CR_SCALING);
			reg_write(priv->regs + TVE_BURST_AMP_ADDR,
				  TVE_720P_AHD_BURST_AMP);
			reg_write(priv->regs + TVE_V_BLANK1_START_ADDR,
				  TVE_720P_AHD_V_BLANK_START);
			reg_write(priv->regs + TVE_V_BLANK1_END_ADDR,
				  TVE_720P_AHD_V_BLANK_END);
			reg_write(priv->regs + TVE_V_BLANK2_START_ADDR,
				  TVE_720P_AHD_V_BLANK_START);
			reg_write(priv->regs + TVE_V_BLANK2_END_ADDR,
				  TVE_720P_AHD_V_BLANK_END);
			reg_write(priv->regs + TVE_H_BLANK_START_ADDR,
				  TVE_720P_AHD_H_BLANK_START);
			reg_write(priv->regs + TVE_H_BLANK_END_ADDR,
				  TVE_720P_AHD_H_BLANK_END);
			reg_write(priv->regs + TVE_H_SYNC_END_ADDR,
				  TVE_720P_AHD_H_SYNC_END);
			reg_write(priv->regs + TVE_BURST_GATE_END_ADDR,
				  TVE_720P_AHD_BURST_GATE_END);
			fsc = TVE_720P_AHD_FSC_SEED;
		} else if (format == HD_A &&
			   (mode == TVE_1080P_25 || mode == TVE_1080P_30)) {
			/* AHD 1080p reuses the CB scaling value for Cr */
			reg_write(priv->regs + TVE_Cr_SCALING_ADDR,
				  TVE_1080P_AHD_CR_SCALING);
			reg_write(priv->regs + TVE_BURST_AMP_ADDR,
				  TVE_1080P_AHD_BURST_AMP);
			reg_write(priv->regs + TVE_H_BLANK_START_ADDR,
				  TVE_1080P_AHD_H_BLANK_START);
			reg_write(priv->regs + TVE_H_BLANK_END_ADDR,
				  TVE_1080P_AHD_H_BLANK_END);
			reg_write(priv->regs + TVE_BURST_GATE_START_ADDR,
				  TVE_BURST_GATE_START_HD);
			reg_write(priv->regs + TVE_BURST_GATE_END_ADDR,
				  TVE_1080P_AHD_BURST_GATE_END);
			fsc = TVE_1080P_AHD_FSC_SEED;
		} else if (format == HD_T && mode == TVE_720P_25) {
			reg_write(priv->regs + TVE_H_PHASE_ADDR, 0);
			reg_write(priv->regs + TVE_H_BLANK_START_ADDR,
				  TVE_TVI_H_BLANK_START);
			reg_write(priv->regs + TVE_H_BLANK_END_ADDR,
				  TVE_TVI_H_BLANK_END);
			reg_write(priv->regs + TVE_H_SYNC_START_ADDR, 0);
			reg_write(priv->regs + TVE_H_SYNC_END_ADDR,
				  TVE_TVI_H_SYNC_END);
			reg_write(priv->regs + TVE_H_BROAD1_START_ADDR,
				  TVE_TVI_H_BROAD1_START);
			reg_write(priv->regs + TVE_H_BROAD1_WIDTH_ADDR,
				  TVE_TVI_H_BROAD1_WIDTH);
			reg_write(priv->regs + TVE_H_BROAD2_START_ADDR,
				  TVE_TVI_H_BROAD2_START);
			reg_write(priv->regs + TVE_H_BROAD2_WIDTH_ADDR,
				  TVE_TVI_H_BROAD2_WIDTH);
			reg_write(priv->regs + TVE_BURST_GATE_START_ADDR,
				  TVE_TVI_BURST_GATE_START);
			reg_write(priv->regs + TVE_BURST_REST_START_ADDR, 0);
			reg_write(priv->regs + TVE_BURST_REST_END_ADDR, 0);
			reg_write(priv->regs + TVE_V_PHASE_ADDR, TVE_TVI_V_PHASE);
			reg_write(priv->regs + TVE_V_BLANK1_START_ADDR,
				  TVE_TVI_V_BLANK_START);
			reg_write(priv->regs + TVE_V_BLANK1_END_ADDR,
				  TVE_TVI_V_BLANK_END);
			reg_write(priv->regs + TVE_V_BLANK2_START_ADDR,
				  TVE_TVI_V_BLANK_START);
			reg_write(priv->regs + TVE_V_BLANK2_END_ADDR,
				  TVE_TVI_V_BLANK_END);
			reg_write(priv->regs + TVE_HALFLINE, 0);
			reg_write(priv->regs + TVE_EQUALIZING1, 0);
			reg_write(priv->regs + TVE_EQUALIZING2, 0);
			reg_write(priv->regs + TVE_V_SYNC1_START_ADDR, 0);
			reg_write(priv->regs + TVE_V_SYNC1_END_ADDR,
				  TVE_TVI_V_SYNC_END);
			reg_write(priv->regs + TVE_V_SYNC2_START_ADDR, 0);
			reg_write(priv->regs + TVE_V_SYNC2_END_ADDR,
				  TVE_TVI_V_SYNC_END);
			reg_write(priv->regs + TVE_SYNC_SCALING_ADDR,
				  TVE_TVI_SYNC_SCALING);
			reg_write(priv->regs + TVE_Y_SCALING_ADDR,
				  TVE_TVI_Y_SCALING);
			reg_write(priv->regs + TVE_BURST_GATE_END_ADDR,
				  TVE_TVI_BURST_GATE_END);
			fsc = TVE_TVI_FSC_SEED;
			ana = TVE_ANA_CTRL_720P_AHD;
		} else {
			u32 hblank;

			if (mode == TVE_1080P_25 || mode == TVE_1080P_30)
				hblank = TVE_H_BLANK_START_1080P;
			else
				hblank = htotal - vm->right_margin;
			reg_write(priv->regs + TVE_H_BLANK_START_ADDR, hblank);
			reg_write(priv->regs + TVE_BURST_GATE_START_ADDR,
				  TVE_BURST_GATE_START_HD);
			reg_write(priv->regs + TVE_BURST_GATE_END_ADDR,
				  TVE_BURST_GATE_END_HD);
		}
		reg_write(priv->regs + TVE_FSC, fsc);

		if (format == HD_A &&
		    (mode == TVE_720P_25 || mode == TVE_720P_30))
			ana = TVE_ANA_CTRL_720P_AHD;
		reg_write(priv->regs + TVE_ANA_CTRL, ana);
		return;
	}

	if (mode == TVE_PAL || mode == TVE_PAL_960H) {
		reg_write(priv->regs + TVE_Y_SCALING_ADDR, TVE_Y_SCALING_PAL);
		reg_write(priv->regs + TVE_Cr_SCALING_ADDR, TVE_CR_SCALING_CVBS);
		reg_write(priv->regs + TVE_H_PHASE_ADDR, TVE_H_PHASE_PAL);
		reg_write(priv->regs + TVE_V_BLANK1_END_ADDR,
			  TVE_PAL_V_BLANK1_END);
		reg_write(priv->regs + TVE_V_BLANK2_END_ADDR,
			  TVE_PAL_V_BLANK2_END);
		reg_write(priv->regs + TVE_ANA_CTRL, TVE_ANA_CTRL_PAL);
	} else {
		reg_write(priv->regs + TVE_Y_SCALING_ADDR, TVE_Y_SCALING_NTSC);
		reg_write(priv->regs + TVE_Cr_SCALING_ADDR, TVE_CR_SCALING_CVBS);
		reg_write(priv->regs + TVE_H_PHASE_ADDR, TVE_H_PHASE_NTSC);
		reg_write(priv->regs + TVE_ANA_CTRL, TVE_ANA_CTRL_NTSC);
	}
}

static void tve_apply_h_timing(struct aic_tve_priv *priv,
			       struct fb_videomode *vm)
{
	u32 hfp = vm->right_margin;
	u32 hsync = vm->hsync_len;
	u32 hbp = vm->left_margin;
	u32 htotal = vm->xres + hbp + hfp + hsync;

	reg_write(priv->regs + TVE_H_BLANK_START_ADDR, 0);
	reg_write(priv->regs + TVE_H_BLANK_END_ADDR, hbp + hsync + hfp);
	reg_write(priv->regs + TVE_H_SYNC_START_ADDR, hfp);
	reg_write(priv->regs + TVE_H_SYNC_END_ADDR, hfp + hsync);
	reg_write(priv->regs + TVE_H_BROAD1_START_ADDR, 0);
	reg_write(priv->regs + TVE_H_BROAD1_WIDTH_ADDR, htotal / 2);
	reg_write(priv->regs + TVE_HALFLINE, htotal / 2);
}

static s32 tve_clk_enable(void)
{
	struct aic_tve_priv *priv = aic_tve_request_drvdata();
	int ret = 0;

	if (priv->sclk_rate) {
		/*
		 * SCLK1 carries CLK_SET_RATE_PARENT: setting its rate also
		 * programs the parent PLL with a multiple the divider uses.
		 */
		ret = clk_set_rate(&priv->sclk, priv->sclk_rate);
		if (ret)
			debug("Failed to set TVE sclk rate %ld\n",
			      priv->sclk_rate);

		if (priv->pix_rate) {
			ret = clk_set_rate(&priv->pclk, priv->pix_rate);
			if (ret)
				debug("Failed to set TVE pixclk %ld\n",
				      priv->pix_rate);
		}
	}

	ret = reset_deassert(&priv->reset);
	if (ret) {
		debug("Couldn't deassert TVE reset\n");
		aic_tve_release_drvdata();
		return ret;
	}

	ret = clk_enable(&priv->mclk);
	if (ret) {
		debug("Couldn't enable TVE mclk\n");
		aic_tve_release_drvdata();
		return ret;
	}

	/* HD modes run the DACs on the 4x serial clock */
	if (priv->option.format != NTSC_PAL && priv->hd_clk.dev &&
	    !priv->hd_clk_on) {
		ret = clk_enable(&priv->hd_clk);
		if (ret) {
			debug("Couldn't enable TVE hd clock\n");
		} else {
			/* The HD clock is the serial clock of the DAC */
			clk_set_rate(&priv->mclk, priv->sclk_rate);
			priv->hd_clk_on = true;
		}
	}

	ret = clk_enable(&priv->sclk);
	if (ret)
		debug("Couldn't enable TVE sclk\n");

	ret = clk_enable(&priv->pclk);
	if (ret)
		debug("Couldn't enable TVE pix clock\n");

	aic_tve_release_drvdata();
	return 0;
}

static s32 tve_enable(void)
{
	struct aic_tve_priv *priv = aic_tve_request_drvdata();
	struct fb_videomode *vm;

	if (!priv->panel || !priv->panel->vm) {
		debug("TVE has no videomode\n");
		aic_tve_release_drvdata();
		return -EINVAL;
	}
	vm = priv->panel->vm;

	tve_set_mode(priv, priv->option.mode);
	tve_set_format(priv, priv->option.format);
	tve_set_auto_load(priv, priv->option.tve_auto_en);
	tve_apply_analog(priv, vm);
	if (priv->option.format == NTSC_PAL)
		tve_apply_h_timing(priv, vm);

	aic_tve_release_drvdata();
	return 0;
}

static s32 tve_pixclk2mclk(ulong pixclk)
{
	struct aic_tve_priv *priv = aic_tve_request_drvdata();

	debug("Current pix-clk is %ld\n", pixclk);
	priv->pix_rate = pixclk;

	if (priv->option.format != NTSC_PAL)
		priv->sclk_rate = pixclk * 4;
	else
		priv->sclk_rate = pixclk * 2;

	aic_tve_release_drvdata();
	return 0;
}

struct tve_videomode_desc {
	enum tve_mode mode;
	enum tve_format format;
	struct fb_videomode vm;
};

/* The videomode of each format, taken from the kernel driver */
static const struct tve_videomode_desc tve_videomodes[] = {
	{	/* SD CVBS NTSC */
		.mode = TVE_NTSC_M, .format = NTSC_PAL,
		.vm = {
			.pixclock = 13500000,
			.xres = 720,
			.right_margin = 0, .left_margin = 76, .hsync_len = 62,
			.yres = 480,
			.lower_margin = 0, .upper_margin = 21, .vsync_len = 1,
			.flag = DISPLAY_FLAGS_HSYNC_LOW | DISPLAY_FLAGS_VSYNC_LOW |
				DISPLAY_FLAGS_INTERLACED,
		},
	},
	{	/* SD CVBS PAL */
		.mode = TVE_PAL, .format = NTSC_PAL,
		.vm = {
			.pixclock = 13500000,
			.xres = 720,
			.right_margin = 0, .left_margin = 80, .hsync_len = 64,
			.yres = 576,
			.lower_margin = 0, .upper_margin = 23, .vsync_len = 1,
			.flag = DISPLAY_FLAGS_HSYNC_LOW | DISPLAY_FLAGS_VSYNC_LOW |
				DISPLAY_FLAGS_INTERLACED,
		},
	},
	{	/* AHD 720p25, 20 extra active pixels for source detection */
		.mode = TVE_720P_25, .format = HD_A,
		.vm = {
			.pixclock = 37125000,
			.xres = 1300,
			.right_margin = 426, .left_margin = 131, .hsync_len = 123,
			.yres = 720,
			.lower_margin = 2, .upper_margin = 24, .vsync_len = 4,
			.flag = DISPLAY_FLAGS_HSYNC_LOW | DISPLAY_FLAGS_VSYNC_LOW,
		},
	},
	{
		.mode = TVE_720P_30, .format = HD_A,
		.vm = {
			.pixclock = 37125000,
			.xres = 1280,
			.right_margin = 58, .left_margin = 189, .hsync_len = 123,
			.yres = 725,
			.lower_margin = 0, .upper_margin = 21, .vsync_len = 4,
			.flag = DISPLAY_FLAGS_HSYNC_LOW | DISPLAY_FLAGS_VSYNC_LOW,
		},
	},
	{
		.mode = TVE_720P_30, .format = HD_C,
		.vm = {
			.pixclock = 37125000,
			.xres = 1280,
			.right_margin = 150, .left_margin = 150, .hsync_len = 70,
			.yres = 720,
			.lower_margin = 10, .upper_margin = 10, .vsync_len = 10,
			.flag = DISPLAY_FLAGS_HSYNC_LOW | DISPLAY_FLAGS_VSYNC_LOW,
		},
	},
	{
		.mode = TVE_720P_25, .format = HD_T,
		.vm = {
			.pixclock = 37125000,
			.xres = 1280,
			.right_margin = 404, .left_margin = 216, .hsync_len = 80,
			.yres = 720,
			.lower_margin = 5, .upper_margin = 20, .vsync_len = 5,
			.flag = DISPLAY_FLAGS_HSYNC_LOW | DISPLAY_FLAGS_VSYNC_LOW,
		},
	},
	{	/* AHD 1080p: the horizontal blank sits into the front porch */
		.mode = TVE_1080P_25, .format = HD_A,
		.vm = {
			.pixclock = 61875000,
			.xres = 1920,
			.right_margin = 84, .left_margin = 46, .hsync_len = 150,
			.yres = 1080,
			.lower_margin = 3, .upper_margin = 37, .vsync_len = 5,
			.flag = DISPLAY_FLAGS_HSYNC_LOW | DISPLAY_FLAGS_VSYNC_LOW,
		},
	},
	{
		.mode = TVE_1080P_30, .format = HD_A,
		.vm = {
			.pixclock = 74250000,
			.xres = 1920,
			.right_margin = 84, .left_margin = 46, .hsync_len = 150,
			.yres = 1080,
			.lower_margin = 3, .upper_margin = 37, .vsync_len = 5,
			.flag = DISPLAY_FLAGS_HSYNC_LOW | DISPLAY_FLAGS_VSYNC_LOW,
		},
	},
	{
		.mode = TVE_1080P_25, .format = HD_T,
		.vm = {
			.pixclock = 61875000,
			.xres = 1920,
			.right_margin = 4, .left_margin = 126, .hsync_len = 150,
			.yres = 1080,
			.lower_margin = 3, .upper_margin = 37, .vsync_len = 5,
			.flag = DISPLAY_FLAGS_HSYNC_LOW | DISPLAY_FLAGS_VSYNC_LOW,
		},
	},
	{
		.mode = TVE_1080P_30, .format = HD_T,
		.vm = {
			.pixclock = 74250000,
			.xres = 1920,
			.right_margin = 4, .left_margin = 126, .hsync_len = 150,
			.yres = 1080,
			.lower_margin = 3, .upper_margin = 37, .vsync_len = 5,
			.flag = DISPLAY_FLAGS_HSYNC_LOW | DISPLAY_FLAGS_VSYNC_LOW,
		},
	},
};

static s32 tve_lookup_videomode(struct aic_tve_priv *priv,
				struct fb_videomode *vm)
{
	const struct tve_videomode_desc *desc = NULL;
	int i;

	for (i = 0; i < ARRAY_SIZE(tve_videomodes); i++) {
		if (tve_videomodes[i].mode == priv->option.mode &&
		    tve_videomodes[i].format == priv->option.format) {
			desc = &tve_videomodes[i];
			break;
		}
	}

	if (!desc) {
		pr_err("TVE: no videomode for mode %d format %d\n",
		       priv->option.mode, priv->option.format);
		return -EINVAL;
	}

	memcpy(vm, &desc->vm, sizeof(*vm));
	return 0;
}

static s32 tve_get_videomode(struct fb_videomode *vm)
{
	struct aic_tve_priv *priv = aic_tve_request_drvdata();
	s32 ret;

	ret = tve_lookup_videomode(priv, vm);

	aic_tve_release_drvdata();
	return ret;
}

static struct aic_panel_funcs tve_builtin_panel_funcs = {
	.prepare = panel_default_prepare,
	.enable = panel_default_enable,
	.get_video_mode = panel_default_get_video_mode,
	.register_callback = panel_register_callback,
};

static struct aic_panel *tve_get_panel(struct di_funcs *self)
{
	struct aic_tve_priv *priv = container_of(self, struct aic_tve_priv, funcs);
	struct panel_priv *ppriv = &priv->builtin_panel;

	if (tve_lookup_videomode(priv, &priv->builtin_vm))
		return NULL;

	panel_init(ppriv, NULL, &priv->builtin_vm, &tve_builtin_panel_funcs,
		   NULL);

	return &ppriv->panel;
}

static s32 tve_attach_panel(struct aic_panel *panel)
{
	struct aic_tve_priv *priv = aic_tve_request_drvdata();

	priv->panel = panel;
	aic_tve_release_drvdata();
	return 0;
}

static s32 tve_select(struct di_funcs *self)
{
	g_aic_tve_priv = container_of(self, struct aic_tve_priv, funcs);
	return 0;
}

static int init_module_funcs(struct udevice *dev)
{
	struct aic_tve_priv *priv = dev_get_priv(dev);

	priv->funcs.clk_enable = tve_clk_enable;
	priv->funcs.enable = tve_enable;
	priv->funcs.attach_panel = tve_attach_panel;
	priv->funcs.pixclk2mclk = tve_pixclk2mclk;
	priv->funcs.get_videomode = tve_get_videomode;
	priv->funcs.get_panel = tve_get_panel;
	priv->funcs.select = tve_select;
	return 0;
}

static void tve_parse_dt(struct udevice *dev, struct aic_tve_priv *priv)
{
	const char *name;

	name = dev_read_string(dev, "tv-mode");
	if (name)
		priv->option.mode = tve_mode_from_string(name);
	else
		priv->option.mode = TVE_NTSC_M;

	name = dev_read_string(dev, "tv-format");
	if (name)
		priv->option.format = tve_format_from_string(name);
	else
		priv->option.format = NTSC_PAL;

	priv->option.tve_auto_en = dev_read_bool(dev, "tve-auto");
}

static int tve_probe(struct udevice *dev)
{
	struct aic_tve_priv *priv = dev_get_priv(dev);
	int ret;

	priv->dev = dev;
	g_aic_tve_priv = priv;

	priv->regs = (void *)dev_read_addr(dev);
	if (IS_ERR(priv->regs))
		return PTR_ERR(priv->regs);

	ret = clk_get_by_name(dev, "tve", &priv->mclk);
	if (ret) {
		debug("Couldn't get tve clock\n");
		return ret;
	}

	ret = clk_get_by_name(dev, "sclk1", &priv->sclk);
	if (ret) {
		debug("Couldn't get tve sclk1 clock\n");
		return ret;
	}

	ret = clk_get_by_name(dev, "pix", &priv->pclk);
	if (ret) {
		debug("Couldn't get tve pix clock\n");
		return ret;
	}

	if (clk_get_by_name(dev, "tve-hd", &priv->hd_clk))
		priv->hd_clk.dev = NULL;

	ret = reset_get_by_name(dev, "tve", &priv->reset);
	if (ret) {
		debug("Couldn't get tve reset\n");
		return ret;
	}

	tve_parse_dt(dev, priv);

	init_module_funcs(dev);
	return 0;
}

static const struct udevice_id tve_match_ids[] = {
	{ .compatible = "artinchip,aic-tve-v1.0" },
	{ /* sentinel */ },
};

U_BOOT_DRIVER(disp_tve) = {
	.name      = "disp_tve",
	.id        = UCLASS_DISPLAY,
	.of_match  = tve_match_ids,
	.probe     = tve_probe,
	.priv_auto = sizeof(struct aic_tve_priv),
};
