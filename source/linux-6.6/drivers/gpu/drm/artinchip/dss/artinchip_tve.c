// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2025-2026 ArtInChip Technology Co., Ltd.
 * Authors:  ArtInChip
 */

#include <linux/component.h>
#include <linux/of.h>
#include <linux/clk.h>
#include <linux/reset.h>
#include <linux/pinctrl/consumer.h>

#include <drm/drm_atomic.h>
#include <drm/drm_bridge.h>
#include <drm/drm_of.h>
#include <drm/drm_print.h>
#include <drm/drm_panel.h>
#include <drm/drm_probe_helper.h>
#include <drm/drm_atomic_helper.h>
#include <drm/drm_simple_kms_helper.h>

#include "artinchip_drm_drv.h"
#include "artinchip_tve.h"

#define TVE_SYNC_SCALING_CVBS	0x60
#define TVE_Y_SCALING_NTSC	0x60
#define TVE_Y_SCALING_PAL	0x40
#define TVE_Y_SCALING_HD	0x50
#define TVE_BURST_AMP_CVBS	0x28
#define TVE_CR_SCALING_CVBS	0xa0
#define TVE_CB_SCALING_HD	0xf0
#define TVE_CR_SCALING_HD	0xc0
#define TVE_H_PHASE_NTSC	0x10
#define TVE_H_PHASE_PAL		0x0f
#define TVE_ANA_CTRL_NTSC	0x0202f010
#define TVE_ANA_CTRL_PAL	0x0202f010
#define TVE_ANA_CTRL_720P_AHD	0x0202f010
#define TVE_ANA_CTRL_HD		0x0202f011
#define TVE_PAL_V_BLANK1_END	21
#define TVE_PAL_V_BLANK2_END	334
#define TVE_BURST_GATE_START_HD	0x8d
#define TVE_BURST_GATE_END_HD	0xc8
#define TVE_FSC_SEED_HD		0x245ccccc
#define TVE_CVI_V_PHASE		748
#define TVE_CVI_V_BLANK_START	748
#define TVE_CVI_UV_SCALING	229
#define TVE_CVI_BURST_AMP	25
#define TVE_CVI_FSC_SEED	0x24444444
#define TVE_H_BLANK_START_1080P	1592
#define TVE_720P_AHD_CR_SCALING	0xf0
#define TVE_720P_AHD_BURST_AMP	0x24
#define TVE_720P_AHD_V_BLANK_START	748
#define TVE_720P_AHD_V_BLANK_END	0x1c
#define TVE_720P_AHD_H_BLANK_START	1604
#define TVE_720P_AHD_H_BLANK_END	310
#define TVE_720P_AHD_H_SYNC_END	127
#define TVE_720P_AHD_BURST_GATE_END	208
#define TVE_720P_AHD_FSC_SEED	0x13c42c6f
#define TVE_1080P_AHD_CR_SCALING	0xf0
#define TVE_1080P_AHD_BURST_AMP		0x24
#define TVE_1080P_AHD_H_BLANK_START	0x880
#define TVE_1080P_AHD_H_BLANK_END	0x100
#define TVE_1080P_AHD_BURST_GATE_END	0xd8
#define TVE_1080P_AHD_FSC_SEED		0x14b298b7
#define TVE_TVI_SYNC_SCALING	128
#define TVE_TVI_Y_SCALING	97
#define TVE_TVI_H_BLANK_START	1576
#define TVE_TVI_H_BLANK_END	296
#define TVE_NTSC_PAL_H_BLANK_START	0
#define TVE_NTSC_PAL_H_BLANK_END	141
#define TVE_TVI_H_SYNC_END	80
#define TVE_TVI_H_BROAD1_START	296
#define TVE_TVI_H_BROAD1_WIDTH	1576
#define TVE_TVI_H_BROAD2_START	296
#define TVE_TVI_H_BROAD2_WIDTH	1576
#define TVE_TVI_BURST_GATE_START	100
#define TVE_TVI_BURST_GATE_END	171
#define TVE_TVI_V_PHASE	747
#define TVE_TVI_V_BLANK_START	745
#define TVE_TVI_V_BLANK_END	25
#define TVE_TVI_V_SYNC_END	5
#define TVE_TVI_FSC_SEED	0x245da47e

struct tve_option {
	enum tve_mode mode;
	enum tve_format format;
	bool tve_auto_en;
};

struct artinchip_tve {
	struct device *dev;
	struct drm_connector connector;
	struct drm_encoder encoder;
	struct drm_display_mode *aic_tv_mode;

	struct tve_option option;

	void __iomem *regs;
	struct clk *mclk;
	struct clk *sclk;
	struct clk *pclk;
	struct clk *hd_clk;
	bool hd_clk_on;
	bool mclk_on;
	struct reset_control *reset;
};

struct artinchip_tve_desc {
	enum tve_mode mode;
	enum tve_format format;
	const struct drm_display_mode *display_mode;
	struct {
		unsigned int width;
		unsigned int height;
	} size;
};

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

static const struct drm_display_mode ntsc_mode = {
	.clock = 13500,
	.hdisplay = 720,
	.hsync_start = 720 + 0,
	.hsync_end = 720 + 0 + 62,
	.htotal = 720 + 76 + 0 + 62,

	.vdisplay = 480,
	.vsync_start = 480 + 0,
	.vsync_end = 480 + 0 + 1,
	.vtotal = 480 + 21 + 0 + 1,
	.flags = DRM_MODE_FLAG_NHSYNC | DRM_MODE_FLAG_NVSYNC |
		 DRM_MODE_FLAG_INTERLACE,
};

static const struct drm_display_mode pal_mode = {
	.clock = 13500,
	.hdisplay = 720,
	.hsync_start = 720 + 0,
	.hsync_end = 720 + 0 + 64,
	.htotal = 720 + 80 + 0 + 64,

	.vdisplay = 576,
	.vsync_start = 576 + 0,
	.vsync_end = 576 + 0 + 1,
	.vtotal = 576 + 23 + 0 + 1,
	.flags = DRM_MODE_FLAG_NHSYNC | DRM_MODE_FLAG_NVSYNC |
		 DRM_MODE_FLAG_INTERLACE,
};

/* AHD 720p25: 20 extra pixels of active width for source device detection */
static const struct drm_display_mode p_720p_25_ahd_mode = {
	.clock = 37125,
	.hdisplay = 1300,
	.hsync_start = 1300 + 426,
	.hsync_end = 1300 + 426 + 123,
	.htotal = 1300 + 131 + 426 + 123,

	.vdisplay = 720,
	.vsync_start = 720 + 2,
	.vsync_end = 720 + 2 + 4,
	.vtotal = 720 + 24 + 2 + 4,
	.flags = DRM_MODE_FLAG_NHSYNC | DRM_MODE_FLAG_NVSYNC,
};

/* TVI 720p25: own geometry, no extra active pixels */
static const struct drm_display_mode p_720p_25_tvi_mode = {
	.clock = 37125,
	.hdisplay = 1280,
	.hsync_start = 1280 + 404,
	.hsync_end = 1280 + 404 + 80,
	.htotal = 1280 + 216 + 404 + 80,

	.vdisplay = 720,
	.vsync_start = 720 + 5,
	.vsync_end = 720 + 5 + 5,
	.vtotal = 720 + 20 + 5 + 5,
	.flags = DRM_MODE_FLAG_NHSYNC | DRM_MODE_FLAG_NVSYNC,
};

static const struct drm_display_mode p_720p_30_ahd_mode = {
	.clock = 37125,
	.hdisplay = 1280,
	.hsync_start = 1280 + 58,
	.hsync_end = 1280 + 58 + 123,
	.htotal = 1280 + 189 + 58 + 123,

	.vdisplay = 725,
	.vsync_start = 725 + 0,
	.vsync_end = 725 + 0 + 4,
	.vtotal = 725 + 21 + 0 + 4,
	.flags = DRM_MODE_FLAG_NHSYNC | DRM_MODE_FLAG_NVSYNC,
};

static const struct drm_display_mode p_720p_30_cvi_mode = {
	.clock = 37125,
	.hdisplay = 1280,
	.hsync_start = 1280 + 150,
	.hsync_end = 1280 + 150 + 70,
	.htotal = 1280 + 150 + 150 + 70,

	.vdisplay = 720,
	.vsync_start = 720 + 10,
	.vsync_end = 720 + 10 + 10,
	.vtotal = 720 + 10 + 10 + 10,
	.flags = DRM_MODE_FLAG_NHSYNC | DRM_MODE_FLAG_NVSYNC
};

static const struct drm_display_mode p_1080p_25_tvi_mode = {
	.clock = 61875,
	.hdisplay = 1920,
	.hsync_start = 1920 + 4,
	.hsync_end = 1920 + 4 + 150,
	.htotal = 1920 + 126 + 4 + 150,

	.vdisplay = 1080,
	.vsync_start = 1080 + 3,
	.vsync_end = 1080 + 3 + 5,
	.vtotal = 1080 + 37 + 3 + 5,
	.flags = DRM_MODE_FLAG_NHSYNC | DRM_MODE_FLAG_NVSYNC
};

static const struct drm_display_mode p_1080p_30_tvi_mode = {
	.clock = 74250,
	.hdisplay = 1920,
	.hsync_start = 1920 + 4,
	.hsync_end = 1920 + 4 + 150,
	.htotal = 1920 + 126 + 4 + 150,

	.vdisplay = 1080,
	.vsync_start = 1080 + 3,
	.vsync_end = 1080 + 3 + 5,
	.vtotal = 1080 + 37 + 3 + 5,
	.flags = DRM_MODE_FLAG_NHSYNC | DRM_MODE_FLAG_NVSYNC
};

/* AHD 1080p: the horizontal blank sits further into the front porch */
static const struct drm_display_mode p_1080p_25_ahd_mode = {
	.clock = 61875,
	.hdisplay = 1920,
	.hsync_start = 1920 + 84,
	.hsync_end = 1920 + 84 + 150,
	.htotal = 1920 + 46 + 84 + 150,

	.vdisplay = 1080,
	.vsync_start = 1080 + 3,
	.vsync_end = 1080 + 3 + 5,
	.vtotal = 1080 + 37 + 3 + 5,
	.flags = DRM_MODE_FLAG_NHSYNC | DRM_MODE_FLAG_NVSYNC
};

static const struct drm_display_mode p_1080p_30_ahd_mode = {
	.clock = 74250,
	.hdisplay = 1920,
	.hsync_start = 1920 + 84,
	.hsync_end = 1920 + 84 + 150,
	.htotal = 1920 + 46 + 84 + 150,

	.vdisplay = 1080,
	.vsync_start = 1080 + 3,
	.vsync_end = 1080 + 3 + 5,
	.vtotal = 1080 + 37 + 3 + 5,
	.flags = DRM_MODE_FLAG_NHSYNC | DRM_MODE_FLAG_NVSYNC
};

/*
 * Display mode table. The (mode, format) pair selects the output
 * format, where format HD_A = AHD, HD_C = CVI, HD_T = TVI,
 * NTSC_PAL = SD CVBS:
 *   (ntsc-m,  NTSC_PAL): SD CVBS NTSC
 *   (pal,     NTSC_PAL): SD CVBS PAL
 *   (720p-25, HD_A): AHD 720p25
 *   (720p-30, HD_A): AHD 720p30
 *   (720p-30, HD_C): CVI 720p30
 *   (720p-25, HD_T): TVI 720p25
 *   (1080p-25/30, HD_A): AHD 1080p25/30
 *   (1080p-25/30, HD_T): TVI 1080p25/30
 */
static const struct artinchip_tve_desc tve_desc[] = {
	{
		.display_mode = &ntsc_mode,
		.mode = TVE_NTSC_M,
		.format = NTSC_PAL,
		.size = {
			.width = 154,
			.height = 90,
		},
	},
	{
		.display_mode = &pal_mode,
		.mode = TVE_PAL,
		.format = NTSC_PAL,
		.size = {
			.width = 154,
			.height = 90,
		},
	},
	{
		.display_mode = &p_720p_25_ahd_mode,
		.mode = TVE_720P_25,
		.format = HD_A,
		.size = {
			.width = 154,
			.height = 90,
		},
	},
	{
		.display_mode = &p_720p_30_ahd_mode,
		.mode = TVE_720P_30,
		.format = HD_A,
		.size = {
			.width = 154,
			.height = 90,
		},
	},
	{
		.display_mode = &p_720p_30_cvi_mode,
		.mode = TVE_720P_30,
		.format = HD_C,
		.size = {
			.width = 154,
			.height = 90,
		},
	},
	{
		.display_mode = &p_720p_25_tvi_mode,
		.mode = TVE_720P_25,
		.format = HD_T,
		.size = {
			.width = 154,
			.height = 90,
		},
	},
	{
		.display_mode = &p_1080p_25_ahd_mode,
		.mode = TVE_1080P_25,
		.format = HD_A,
		.size = {
			.width = 154,
			.height = 90,
		},
	},
	{
		.display_mode = &p_1080p_30_ahd_mode,
		.mode = TVE_1080P_30,
		.format = HD_A,
		.size = {
			.width = 154,
			.height = 90,
		},
	},
	{
		.display_mode = &p_1080p_25_tvi_mode,
		.mode = TVE_1080P_25,
		.format = HD_T,
		.size = {
			.width = 154,
			.height = 90,
		},
	},
	{
		.display_mode = &p_1080p_30_tvi_mode,
		.mode = TVE_1080P_30,
		.format = HD_T,
		.size = {
			.width = 154,
			.height = 90,
		},
	},
};

static void set_tve_mode(struct artinchip_tve *tve, u32 value)
{
	reg_set_bits(tve->regs + TVE_CTL1,
			TVE_CTL1_MODE_MASK,
			TVE_CTL1_MODE(value));
	DRM_DEBUG_DRIVER("Set TVE mode to %u\n", value);
}

static void set_tve_format(struct artinchip_tve *tve, u32 value)
{
	reg_set_bits(tve->regs + TVE_CTL2,
			TVE_CTL2_FORMAT_MASK,
			TVE_CTL2_FORMAT(value));
	DRM_DEBUG_DRIVER("Set TVE format to %u\n", value);
}

static void set_tve_auto_load_en(struct artinchip_tve *tve, bool enable)
{
	if (enable) {
		reg_set_bit(tve->regs + TVE_CTL2, TVE_CTL2_AUTO_EN);
		DRM_DEBUG_DRIVER("Enabled TVE auto load\n");
	} else {
		reg_clr_bit(tve->regs + TVE_CTL2, TVE_CTL2_AUTO_EN);
		DRM_DEBUG_DRIVER("Disabled TVE auto load\n");
	}
}

static void tve_apply_cvi(struct artinchip_tve *tve)
{
	reg_write(tve->regs + TVE_V_PHASE_ADDR, TVE_CVI_V_PHASE);
	reg_write(tve->regs + TVE_V_BLANK1_START_ADDR, TVE_CVI_V_BLANK_START);
	reg_write(tve->regs + TVE_V_BLANK2_START_ADDR, TVE_CVI_V_BLANK_START);
	reg_write(tve->regs + TVE_UV_SCALING_ADDR, TVE_CVI_UV_SCALING);
	reg_write(tve->regs + TVE_BURST_AMP_ADDR, TVE_CVI_BURST_AMP);
}

static void tve_apply_ahd_720p(struct artinchip_tve *tve)
{
	/* AHD 720p reuses the CB scaling value for Cr */
	reg_write(tve->regs + TVE_Cr_SCALING_ADDR, TVE_720P_AHD_CR_SCALING);
	reg_write(tve->regs + TVE_BURST_AMP_ADDR, TVE_720P_AHD_BURST_AMP);
	reg_write(tve->regs + TVE_V_BLANK1_START_ADDR, TVE_720P_AHD_V_BLANK_START);
	reg_write(tve->regs + TVE_V_BLANK1_END_ADDR, TVE_720P_AHD_V_BLANK_END);
	reg_write(tve->regs + TVE_V_BLANK2_START_ADDR, TVE_720P_AHD_V_BLANK_START);
	reg_write(tve->regs + TVE_V_BLANK2_END_ADDR, TVE_720P_AHD_V_BLANK_END);
	reg_write(tve->regs + TVE_H_BLANK_START_ADDR, TVE_720P_AHD_H_BLANK_START);
	reg_write(tve->regs + TVE_H_BLANK_END_ADDR, TVE_720P_AHD_H_BLANK_END);
	reg_write(tve->regs + TVE_H_SYNC_END_ADDR, TVE_720P_AHD_H_SYNC_END);
	reg_write(tve->regs + TVE_BURST_GATE_END_ADDR, TVE_720P_AHD_BURST_GATE_END);
}

static void tve_apply_ahd_1080p(struct artinchip_tve *tve)
{
	/* AHD 1080p reuses the CB scaling value for Cr */
	reg_write(tve->regs + TVE_Cr_SCALING_ADDR, TVE_1080P_AHD_CR_SCALING);
	reg_write(tve->regs + TVE_BURST_AMP_ADDR, TVE_1080P_AHD_BURST_AMP);
	reg_write(tve->regs + TVE_H_BLANK_START_ADDR, TVE_1080P_AHD_H_BLANK_START);
	reg_write(tve->regs + TVE_H_BLANK_END_ADDR, TVE_1080P_AHD_H_BLANK_END);
	reg_write(tve->regs + TVE_BURST_GATE_START_ADDR, TVE_BURST_GATE_START_HD);
	reg_write(tve->regs + TVE_BURST_GATE_END_ADDR,
		  TVE_1080P_AHD_BURST_GATE_END);
}

static void tve_apply_tvi_720p25(struct artinchip_tve *tve)
{
	reg_write(tve->regs + TVE_H_PHASE_ADDR, 0);
	reg_write(tve->regs + TVE_H_BLANK_START_ADDR, TVE_TVI_H_BLANK_START);
	reg_write(tve->regs + TVE_H_BLANK_END_ADDR, TVE_TVI_H_BLANK_END);
	reg_write(tve->regs + TVE_H_SYNC_START_ADDR, 0);
	reg_write(tve->regs + TVE_H_SYNC_END_ADDR, TVE_TVI_H_SYNC_END);
	reg_write(tve->regs + TVE_H_BROAD1_START_ADDR, TVE_TVI_H_BROAD1_START);
	reg_write(tve->regs + TVE_H_BROAD1_WIDTH_ADDR, TVE_TVI_H_BROAD1_WIDTH);
	reg_write(tve->regs + TVE_H_BROAD2_START_ADDR, TVE_TVI_H_BROAD2_START);
	reg_write(tve->regs + TVE_H_BROAD2_WIDTH_ADDR, TVE_TVI_H_BROAD2_WIDTH);
	reg_write(tve->regs + TVE_BURST_GATE_START_ADDR, TVE_TVI_BURST_GATE_START);
	reg_write(tve->regs + TVE_BURST_REST_START_ADDR, 0);
	reg_write(tve->regs + TVE_BURST_REST_END_ADDR, 0);
	reg_write(tve->regs + TVE_V_PHASE_ADDR, TVE_TVI_V_PHASE);
	reg_write(tve->regs + TVE_V_BLANK1_START_ADDR, TVE_TVI_V_BLANK_START);
	reg_write(tve->regs + TVE_V_BLANK1_END_ADDR, TVE_TVI_V_BLANK_END);
	reg_write(tve->regs + TVE_V_BLANK2_START_ADDR, TVE_TVI_V_BLANK_START);
	reg_write(tve->regs + TVE_V_BLANK2_END_ADDR, TVE_TVI_V_BLANK_END);
	reg_write(tve->regs + TVE_HALFLINE, 0);
	reg_write(tve->regs + TVE_EQUALIZING1, 0);
	reg_write(tve->regs + TVE_EQUALIZING2, 0);
	reg_write(tve->regs + TVE_V_SYNC1_START_ADDR, 0);
	reg_write(tve->regs + TVE_V_SYNC1_END_ADDR, TVE_TVI_V_SYNC_END);
	reg_write(tve->regs + TVE_V_SYNC2_START_ADDR, 0);
	reg_write(tve->regs + TVE_V_SYNC2_END_ADDR, TVE_TVI_V_SYNC_END);
	reg_write(tve->regs + TVE_SYNC_SCALING_ADDR, TVE_TVI_SYNC_SCALING);
	reg_write(tve->regs + TVE_Y_SCALING_ADDR, TVE_TVI_Y_SCALING);
	reg_write(tve->regs + TVE_BURST_GATE_END_ADDR, TVE_TVI_BURST_GATE_END);
}

static void tve_apply_hd_default(struct artinchip_tve *tve,
				 const struct drm_display_mode *dmode)
{
	u32 hblank;

	if (tve->option.mode == TVE_1080P_25 || tve->option.mode == TVE_1080P_30)
		hblank = TVE_H_BLANK_START_1080P;
	else
		hblank = dmode->htotal - (dmode->hsync_start - dmode->hdisplay);

	reg_write(tve->regs + TVE_H_BLANK_START_ADDR, hblank);
	reg_write(tve->regs + TVE_BURST_GATE_START_ADDR, TVE_BURST_GATE_START_HD);
	reg_write(tve->regs + TVE_BURST_GATE_END_ADDR, TVE_BURST_GATE_END_HD);
}

static void tve_apply_hd(struct artinchip_tve *tve,
			 const struct drm_display_mode *dmode)
{
	enum tve_mode mode = tve->option.mode;
	enum tve_format format = tve->option.format;
	u32 fsc = TVE_FSC_SEED_HD;
	u32 ana = TVE_ANA_CTRL_HD;

	reg_write(tve->regs + TVE_Y_SCALING_ADDR, TVE_Y_SCALING_HD);
	reg_write(tve->regs + TVE_Cb_SCALING_ADDR, TVE_CB_SCALING_HD);
	reg_write(tve->regs + TVE_Cr_SCALING_ADDR, TVE_CR_SCALING_HD);
	reg_write(tve->regs + TVE_H_PHASE_ADDR, 0);

	if (format == HD_C) {
		tve_apply_cvi(tve);
		fsc = TVE_CVI_FSC_SEED;
	} else if (format == HD_A &&
		   (mode == TVE_720P_25 || mode == TVE_720P_30)) {
		tve_apply_ahd_720p(tve);
		fsc = TVE_720P_AHD_FSC_SEED;
		ana = TVE_ANA_CTRL_720P_AHD;
	} else if (format == HD_A &&
		   (mode == TVE_1080P_25 || mode == TVE_1080P_30)) {
		tve_apply_ahd_1080p(tve);
		fsc = TVE_1080P_AHD_FSC_SEED;
	} else if (format == HD_T && mode == TVE_720P_25) {
		tve_apply_tvi_720p25(tve);
		fsc = TVE_TVI_FSC_SEED;
		ana = TVE_ANA_CTRL_720P_AHD;
	} else {
		tve_apply_hd_default(tve, dmode);
	}

	reg_write(tve->regs + TVE_FSC, fsc);
	reg_write(tve->regs + TVE_ANA_CTRL, ana);
}

static void tve_apply_analog(struct artinchip_tve *tve,
			     const struct drm_display_mode *dmode)
{
	enum tve_mode mode = tve->option.mode;

	reg_clr_bit(tve->regs + TVE_CTL1, TVE_CTL1_BIST);

	reg_write(tve->regs + TVE_SYNC_SCALING_ADDR, TVE_SYNC_SCALING_CVBS);
	reg_write(tve->regs + TVE_BURST_AMP_ADDR, TVE_BURST_AMP_CVBS);

	if (tve->option.format != NTSC_PAL) {
		tve_apply_hd(tve, dmode);
		return;
	}

	if (mode == TVE_PAL || mode == TVE_PAL_960H) {
		reg_write(tve->regs + TVE_Y_SCALING_ADDR, TVE_Y_SCALING_PAL);
		reg_write(tve->regs + TVE_Cr_SCALING_ADDR, TVE_CR_SCALING_CVBS);
		reg_write(tve->regs + TVE_H_PHASE_ADDR, TVE_H_PHASE_PAL);
		reg_write(tve->regs + TVE_V_BLANK1_END_ADDR, TVE_PAL_V_BLANK1_END);
		reg_write(tve->regs + TVE_V_BLANK2_END_ADDR, TVE_PAL_V_BLANK2_END);
		reg_write(tve->regs + TVE_ANA_CTRL, TVE_ANA_CTRL_PAL);
	} else {
		reg_write(tve->regs + TVE_Y_SCALING_ADDR, TVE_Y_SCALING_NTSC);
		reg_write(tve->regs + TVE_Cr_SCALING_ADDR, TVE_CR_SCALING_CVBS);
		reg_write(tve->regs + TVE_H_PHASE_ADDR, TVE_H_PHASE_NTSC);
		reg_write(tve->regs + TVE_ANA_CTRL, TVE_ANA_CTRL_NTSC);
	}
}

static void tve_apply_h_timing(struct artinchip_tve *tve,
			       const struct drm_display_mode *mode)
{
	u32 hfp = mode->hsync_start - mode->hdisplay;
	u32 hsync = mode->hsync_end - mode->hsync_start;
	u32 htotal = mode->htotal;

	reg_write(tve->regs + TVE_H_BLANK_START_ADDR, TVE_NTSC_PAL_H_BLANK_START);
	reg_write(tve->regs + TVE_H_BLANK_END_ADDR, TVE_NTSC_PAL_H_BLANK_END);
	reg_write(tve->regs + TVE_H_SYNC_START_ADDR, hfp);
	reg_write(tve->regs + TVE_H_SYNC_END_ADDR, hfp + hsync);
	reg_write(tve->regs + TVE_H_BROAD1_START_ADDR, 0);
	reg_write(tve->regs + TVE_H_BROAD1_WIDTH_ADDR, htotal / 2);
	reg_write(tve->regs + TVE_HALFLINE, htotal / 2);
}

static inline struct artinchip_tve *encoder_to_tve(struct drm_encoder *encoder)
{
	return container_of(encoder, struct artinchip_tve, encoder);
}

static inline struct artinchip_tve *connector_to_tve(struct drm_connector *connector)
{
	return container_of(connector, struct artinchip_tve, connector);
}

static void artinchip_tve_encoder_enable(struct drm_encoder *encoder)
{
	struct artinchip_tve *tve = encoder_to_tve(encoder);

	clk_prepare_enable(tve->sclk);
	clk_prepare_enable(tve->pclk);

	pinctrl_pm_select_default_state(tve->dev);

	DRM_DEBUG_DRIVER("TVE Encoder Enable\n");
}

static void artinchip_tve_encoder_disable(struct drm_encoder *encoder)
{
	struct artinchip_tve *tve = encoder_to_tve(encoder);

	clk_disable_unprepare(tve->pclk);
	clk_disable_unprepare(tve->sclk);

	if (tve->hd_clk && tve->hd_clk_on) {
		clk_disable_unprepare(tve->hd_clk);
		tve->hd_clk_on = false;
	}

	if (tve->mclk_on) {
		clk_disable_unprepare(tve->mclk);
		tve->mclk_on = false;
	}

	reset_control_assert(tve->reset);

	pinctrl_pm_select_sleep_state(tve->dev);

	DRM_DEBUG_DRIVER("TVE Encoder Disable\n");
}

static void
artinchip_tve_atomic_mode_set(struct drm_encoder *encoder,
				struct drm_crtc_state *crtc_state,
				struct drm_connector_state *connector_state)
{
	struct artinchip_tve *tve = encoder_to_tve(encoder);
	struct tve_option *option = &tve->option;
	struct drm_display_mode *mode = &crtc_state->adjusted_mode;
	unsigned long pixclk = mode->clock * 1000;
	unsigned long serial_clk;
	int ret;
	bool hd = option->format != NTSC_PAL;

	if (hd)
		serial_clk = pixclk * 4;
	else
		serial_clk = pixclk * 2;

	clk_set_rate(tve->sclk, serial_clk);
	clk_set_rate(tve->pclk, pixclk);

	ret = reset_control_deassert(tve->reset);
	if (ret) {
		DRM_ERROR("Couldn't deassert\n");
		return;
	}

	if (!tve->mclk_on) {
		ret = clk_prepare_enable(tve->mclk);
		if (ret) {
			DRM_ERROR("Couldn't enable mclk\n");
			reset_control_assert(tve->reset);
			return;
		}
		tve->mclk_on = true;
	}

	if (tve->hd_clk && tve->hd_clk_on != hd) {
		if (hd) {
			ret = clk_prepare_enable(tve->hd_clk);
			if (ret) {
				DRM_ERROR("Couldn't enable hd_clk\n");
				clk_disable_unprepare(tve->mclk);
				tve->mclk_on = false;
				reset_control_assert(tve->reset);
				return;
			}
			tve->hd_clk_on = true;
		} else {
			clk_disable_unprepare(tve->hd_clk);
			tve->hd_clk_on = false;
		}
	}

	clk_set_rate(tve->mclk, serial_clk);

	set_tve_mode(tve, option->mode);
	set_tve_format(tve, option->format);
	set_tve_auto_load_en(tve, option->tve_auto_en);
	tve_apply_analog(tve, mode);
	if (option->format == NTSC_PAL)
		tve_apply_h_timing(tve, mode);
}

static const struct drm_encoder_helper_funcs artinchip_tve_encoder_helper_funcs = {
	.atomic_mode_set = artinchip_tve_atomic_mode_set,
	.enable  = artinchip_tve_encoder_enable,
	.disable = artinchip_tve_encoder_disable,
};

static int artinchip_tve_mode_match(const char *str)
{
	for (int i = 0; i < ARRAY_SIZE(tve_mode_map); i++) {
		if (strcmp(str, tve_mode_map[i].str) == 0) {
			return tve_mode_map[i].mode;
		}
	}

	pr_err("Invalid tve mode properety: %s", str);
	return TVE_NTSC_M;
}

static int artinchip_tve_format_match(const char *str)
{
	for (int i = 0; i < ARRAY_SIZE(tve_format_map); i++) {
		if (strcmp(str, tve_format_map[i].str) == 0) {
			return tve_format_map[i].format;
		}
	}

	pr_err("Invalid tve fotmat properety: %s", str);
	return NTSC_PAL;
}

static int artinchip_tve_connector_get_modes(struct drm_connector *connector)
{
	struct artinchip_tve *tve = connector_to_tve(connector);
	const struct artinchip_tve_desc *desc = NULL;
	struct tve_option *option = &tve->option;
	struct drm_display_mode *mode;
	int i;

	for (i = 0; i < ARRAY_SIZE(tve_desc); i++) {
		if (tve_desc[i].mode == option->mode &&
		    tve_desc[i].format == option->format) {
			desc = &tve_desc[i];
			break;
		}
	}

	if (!desc) {
		DRM_ERROR("Failed to get tve mode\n");
		return 0;
	}

	mode = drm_mode_duplicate(connector->dev, desc->display_mode);
	if (!mode) {
		DRM_ERROR("Failed to duplicate display mode\n");
		return 0;
	}

	drm_mode_probed_add(connector, mode);

	connector->display_info.width_mm = desc->size.width;
	connector->display_info.height_mm = desc->size.height;

	return 1;
}

static const struct drm_connector_helper_funcs artinchip_tve_connector_helper_funcs = {
	.get_modes = artinchip_tve_connector_get_modes,
};

static void artinchip_tve_connector_reset(struct drm_connector *connector)
{
	drm_atomic_helper_connector_reset(connector);
	drm_atomic_helper_connector_tv_reset(connector);
}

static const struct drm_connector_funcs artinchip_connector_funcs = {
	.fill_modes = drm_helper_probe_single_connector_modes,
	.destroy = drm_connector_cleanup,
	.reset = artinchip_tve_connector_reset,
	.atomic_duplicate_state = drm_atomic_helper_connector_duplicate_state,
	.atomic_destroy_state = drm_atomic_helper_connector_destroy_state,
};

static int artinchip_tve_bind(struct device *dev, struct device *master,
				void *data)
{
	struct artinchip_tve *tve = dev_get_drvdata(dev);
	struct device_node *np = dev->of_node;
	struct drm_device *drm_dev = data;
	struct device_node *remote = NULL;
	struct tve_option *option = &tve->option;
	struct drm_encoder *encoder;
	struct drm_connector *connector;
	const char *name;
	int ret;

	tve->dev = dev;
	remote = dev->of_node;

	if (of_property_read_string(remote, "tv-mode", &name))
		option->mode = TVE_NTSC_M;
	else
		option->mode = artinchip_tve_mode_match(name);

	if (of_property_read_string(remote, "tv-format", &name))
		option->format = NTSC_PAL;
	else
		option->format = artinchip_tve_format_match(name);

	tve->option.tve_auto_en = of_property_read_bool(remote, "tve-auto");

	encoder = &tve->encoder;
	encoder->possible_crtcs = drm_of_find_possible_crtcs(drm_dev, np);
	if (encoder->possible_crtcs == 0) {
		DRM_ERROR("TVE find possible_crtcs: %d, no mask\n", encoder->possible_crtcs);
		return -EINVAL;
	}
	DRM_DEBUG_DRIVER("TVE find possible_crtcs: %d\n", encoder->possible_crtcs);

	ret = drm_simple_encoder_init(drm_dev, encoder, DRM_MODE_ENCODER_TVDAC);
	if (ret < 0) {
		DRM_DEV_ERROR(dev, "In TVE driver Failed to initialize encoder: %d\n", ret);
		return ret;
	}

	drm_encoder_helper_add(encoder, &artinchip_tve_encoder_helper_funcs);

	connector = &tve->connector;
	ret = drm_connector_init(drm_dev, connector,
					 &artinchip_connector_funcs,
					 DRM_MODE_CONNECTOR_TV);
	if (ret) {
		DRM_DEV_ERROR(dev, "Failed to initialize connector\n");
		return ret;
	}

	drm_connector_helper_add(connector, &artinchip_tve_connector_helper_funcs);

	connector->interlace_allowed = (option->format == NTSC_PAL);

	ret = drm_connector_attach_encoder(connector, encoder);
	if (ret) {
		DRM_DEV_ERROR(dev, "Failed to attach encoder\n");
		return ret;
	}

	drm_mode_create_tv_properties(drm_dev, DRM_MODE_TV_MODE_NTSC);
	drm_object_attach_property(&tve->connector.base,
							   drm_dev->mode_config.tv_mode_property,
							   DRM_MODE_TV_MODE_NTSC);

	return 0;
}

static void artinchip_tve_unbind(struct device *dev, struct device *master,
				void *data)
{
	struct artinchip_tve *tve = dev_get_drvdata(dev);

	DRM_ERROR("ArtInChip TVE unbind\n");

	/* Release clocks and reset in case encoder_disable was skipped */
	if (tve->hd_clk && tve->hd_clk_on) {
		clk_disable_unprepare(tve->hd_clk);
		tve->hd_clk_on = false;
	}

	if (tve->mclk_on) {
		clk_disable_unprepare(tve->mclk);
		tve->mclk_on = false;
	}

	reset_control_assert(tve->reset);

	drm_connector_cleanup(&tve->connector);
	drm_encoder_cleanup(&tve->encoder);
}

static const struct component_ops artinchip_tve_component_ops = {
	.bind = artinchip_tve_bind,
	.unbind = artinchip_tve_unbind,
};

static int artinchip_tve_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct artinchip_tve *tve;
	struct resource *res;
	int ret;

	tve = devm_kzalloc(&pdev->dev, sizeof(struct artinchip_tve), GFP_KERNEL);
	if (!tve)
		return -ENOMEM;

	dev_set_drvdata(dev, tve);

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	tve->regs = devm_ioremap_resource(dev, res);
	if (IS_ERR(tve->regs))
		return PTR_ERR(tve->regs);

	tve->mclk = devm_clk_get(dev, "tve");
	if (IS_ERR(tve->mclk)) {
		dev_err(dev, "Couldn't get tve clock\n");
		return PTR_ERR(tve->mclk);
	}

	tve->hd_clk = devm_clk_get_optional(dev, "tve-hd");
	if (IS_ERR(tve->hd_clk)) {
		dev_err(dev, "Couldn't get tve-hd clock\n");
		return PTR_ERR(tve->hd_clk);
	}

	tve->sclk = devm_clk_get(dev, "sclk1");
	if (IS_ERR(tve->sclk)) {
		dev_err(dev, "Couldn't get sclk1 clock\n");
		return PTR_ERR(tve->sclk);
	}

	tve->pclk = devm_clk_get(dev, "pix");
	if (IS_ERR(tve->pclk)) {
		dev_err(dev, "Couldn't get pix clock\n");
		return PTR_ERR(tve->pclk);
	}

	tve->reset = devm_reset_control_get(dev, "tve");
	if (IS_ERR(tve->reset)) {
		dev_err(dev, "Couldn't get reset line\n");
		return PTR_ERR(tve->reset);
	}

	ret = component_add(&pdev->dev, &artinchip_tve_component_ops);
	if (ret < 0) {
		dev_err(dev, "Failed to add tve component: %d\n", ret);
		return ret;
	}

	return 0;
}

static int artinchip_tve_remove(struct platform_device *pdev)
{
	component_del(&pdev->dev, &artinchip_tve_component_ops);
	return 0;
}

static const struct of_device_id artinchip_tve_dt_ids[] = {
	{.compatible = "artinchip,aic-tve-v1.0"},
	{ /* sentinel */ },
};
MODULE_DEVICE_TABLE(of, artinchip_tve_dt_ids);

struct platform_driver artinchip_tve_driver = {
	.probe = artinchip_tve_probe,
	.remove = artinchip_tve_remove,
	.driver = {
		   .name = "artinchip-tve",
		   .of_match_table = of_match_ptr(artinchip_tve_dt_ids),
	},
};

