// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2025-2026 ArtInChip Technology Co., Ltd.
 * Authors:  Huahui <huahui.mai@artinchip.com>
 */

#include <asm/unaligned.h>

#include <linux/component.h>
#include <linux/of.h>
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/reset.h>
#include <linux/pinctrl/consumer.h>
#include <linux/iopoll.h>
#include <linux/phy/phy-mipi-dphy.h>
#include <linux/phy/phy.h>
#include <linux/sprintf.h>

#include <drm/drm_bridge.h>
#include <drm/drm_of.h>
#include <drm/drm_panel.h>
#include <drm/drm_probe_helper.h>
#include <drm/drm_atomic_helper.h>
#include <drm/drm_simple_kms_helper.h>
#include <drm/drm_mipi_dsi.h>

#include <video/mipi_display.h>

#include "artinchip_drm_drv.h"
#include "artinchip_dsi.h"

#define DSI_MAX_INSTANCES	2

struct artinchip_dsi_mgr {
	struct artinchip_dsi *dsi[DSI_MAX_INSTANCES];
};

static struct artinchip_dsi_mgr g_dsi_mgr;

struct artinchip_dsi {
	struct device *dev;
	struct drm_connector connector;
	struct drm_encoder encoder;
	struct drm_panel *panel;

	struct mipi_dsi_host host;

	void __iomem *regs;
	struct clk *mclk;
	struct clk *sclk;
	struct clk *pclk;
	struct reset_control *reset;

	struct phy		*dphy;
	union phy_configure_opts phy_opts;
	struct mipi_dsi_device	*device;

	u32 lp_rate;
	u32 ln_assign;
	u32 ln_polrs;
	bool clk_inv;

	/* Dual DSI */
	unsigned int id;
	bool is_bonded;
	bool host_registered;
	struct artinchip_dsi *slave;
};

static inline struct artinchip_dsi *encoder_to_dsi(struct drm_encoder *encoder)
{
	return container_of(encoder, struct artinchip_dsi, encoder);
}

static inline struct artinchip_dsi *connector_to_dsi(struct drm_connector *connector)
{
	return container_of(connector, struct artinchip_dsi, connector);
}

static inline struct artinchip_dsi *host_to_artinchip_dsi(struct mipi_dsi_host *host)
{
	return container_of(host, struct artinchip_dsi, host);
}

static void
artinchip_dsi_host_init(struct artinchip_dsi *dsi, unsigned long mode_flags)
{
	struct phy_configure_opts_mipi_dphy *cfg = &dsi->phy_opts.mipi_dphy;
	u32 div, sclk_mhz;

	reg_set_bit(dsi->regs + DSI_CTL, DSI_CTL_EN);

	reg_write(dsi->regs + DSI_LANE_CFG, dsi->ln_assign);
	reg_set_bits(dsi->regs + DSI_ANA_CFG1,
		     DSI_DATA_LANE_POL_MASK, DSI_DATA_LANE_POL(dsi->ln_polrs));

	if (dsi->clk_inv)
		reg_set_bit(dsi->regs + DSI_ANA_CFG1, DSI_DATA_CLK_POL);
	else
		reg_clr_bit(dsi->regs + DSI_ANA_CFG1, DSI_DATA_CLK_POL);

	div = cfg->hs_clk_rate / 8 / dsi->lp_rate;
	reg_set_bits(dsi->regs + DSI_CLK_CFG,
		     DSI_CLK_CFG_TO_DIV_MASK | DSI_CLK_CFG_LP_DIV_MASK,
		     DSI_CLK_CFG_TO_DIV(div) | DSI_CLK_CFG_LP_DIV(div));

	reg_clr_bits(dsi->regs + DSI_CTL, DSI_CTL_PKG_CFG_BTA_EN);

	reg_set_bits(dsi->regs + DSI_CTL,
		     DSI_CTL_PKG_CFG_CRC_RX_EN | DSI_CTL_PKG_CFG_ECC_RX_EN,
		     DSI_CTL_PKG_CFG_CRC_RX_EN | DSI_CTL_PKG_CFG_ECC_RX_EN);

	reg_set_bits(dsi->regs + DSI_DPI_LPTX_TIME,
		     DSI_DPI_LPTX_TIME_OUTVACT_MASK | DSI_DPI_LPTX_TIME_INVACT_MASK,
		     DSI_DPI_LPTX_TIME_OUTVACT(64) | DSI_DPI_LPTX_TIME_INVACT(64));

	reg_write(dsi->regs + DSI_PHY_RD_TIME, 50);

	sclk_mhz = cfg->hs_clk_rate / 1000000;
	reg_set_bits(dsi->regs + DSI_PHY_CLK_TIME,
		     DSI_PHY_CLK_TIME_HS2LP_MASK | DSI_PHY_CLK_TIME_LP2HS_MASK,
		     DSI_PHY_CLK_TIME_HS2LP(DIV_ROUND_UP(sclk_mhz, 30) + 16) |
		     DSI_PHY_CLK_TIME_LP2HS(DIV_ROUND_UP(sclk_mhz * 11, 100) + 18));
	reg_set_bits(dsi->regs + DSI_PHY_DATA_TIME,
		     DSI_PHY_DATA_TIME_HS2LP_MASK | DSI_PHY_DATA_TIME_LP2HS_MASK,
		     DSI_PHY_DATA_TIME_HS2LP(DIV_ROUND_UP(sclk_mhz, 40) + 10) |
		     DSI_PHY_DATA_TIME_LP2HS(DIV_ROUND_UP(sclk_mhz * 3, 32) + 14));

	reg_set_bits(dsi->regs + DSI_TO_CNT_CFG,
		     DSI_TO_CNT_CFG_HSTX_MASK | DSI_TO_CNT_CFG_LPRX_MASK,
		     DSI_TO_CNT_CFG_HSTX(0) | DSI_TO_CNT_CFG_LPRX(0));

	reg_clr_bits(dsi->regs + DSI_PHY_CFG,
		     DSI_PHY_CFG_HSCLK_REQ | DSI_PHY_CFG_AUTO_CLK_EN);
}

static void artinchip_dsi_host_reset(struct artinchip_dsi *dsi)
{
	reg_set_bit(dsi->regs + DSI_PHY_CFG, DSI_PHY_CFG_RST_SHUTDOWNZ);
	udelay(5);

	reg_set_bit(dsi->regs + DSI_PHY_CFG, DSI_PHY_CFG_RST_RSTN);
	udelay(5);
}

static void artinchip_dsi_adjust_phy_config(struct artinchip_dsi *dsi)
{
	struct mipi_dsi_device *device = dsi->device;

	reg_set_bits(dsi->regs + DSI_PHY_CFG, DSI_PHY_CFG_LP11_TIME_MASK,
		     DSI_PHY_CFG_LP11_TIME(10));
	reg_set_bits(dsi->regs + DSI_PHY_CFG, DSI_PHY_CFG_DATA_LANE_MASK,
		     DSI_PHY_CFG_DATA_LANE(device->lanes - 1));
	udelay(5);

	reg_set_bit(dsi->regs + DSI_PHY_CFG, DSI_PHY_CFG_RST_CLK_EN);
}

static void artinchip_dsi_start_hs_clk(struct artinchip_dsi *dsi)
{
	int ret;
	u32 val;

	ret = readl_poll_timeout(dsi->regs + DSI_PHY_STA,
		val, val & DSI_PHY_STA_STOP_STATE_C,
		1000, DSI_TIMEOUT_US);
	if (ret) {
		dev_err(dsi->dev, "Timeout during wait start hs clk\n");
		return;
	}

	reg_set_bit(dsi->regs + DSI_PHY_CFG, DSI_PHY_CFG_HSCLK_REQ);
}

static void artinchip_dsi_stop_hs_clk(struct artinchip_dsi *dsi)
{
	int ret;
	u32 val;

	reg_clr_bit(dsi->regs + DSI_PHY_CFG, DSI_PHY_CFG_HSCLK_REQ);

	ret = readl_poll_timeout(dsi->regs + DSI_PHY_STA,
		val, val & DSI_PHY_STA_STOP_STATE_C,
		1000, DSI_TIMEOUT_US);
	if (ret) {
		dev_err(dsi->dev, "Timeout during wait stop hs clk\n");
		return;
	}
}

static void artinchip_dsi_dpi_config(struct artinchip_dsi *dsi,
				const struct drm_display_mode *mode)
{
	struct mipi_dsi_device *device = dsi->device;
	u32 if_cfg_fmt[] = {0, 0, 1, 2};
	u32 in_fmt_dt[] = {5, 3, 3, 0};
	u32 polarity;

	reg_clr_bits(dsi->regs + DSI_DPI_IF_CFG,
		     DSI_DPI_IF_CFG_SHUTD | DSI_DPI_IF_CFG_COLORM);
	reg_set_bits(dsi->regs + DSI_DPI_IF_CFG, DSI_DPI_IF_CFG_FMT_MASK,
		     DSI_DPI_IF_CFG_FMT(if_cfg_fmt[device->format]));

	reg_set_bits(dsi->regs + DSI_DPI_IN_FMT, DSI_DPI_IN_FMT_DT_MASK,
		     DSI_DPI_IN_FMT_DT(in_fmt_dt[device->format]));

	if (device->format == MIPI_DSI_FMT_RGB666_PACKED)
		reg_set_bit(dsi->regs + DSI_DPI_IN_FMT, DSI_DPI_IN_FMT_LOOSELY18);
	else
		reg_clr_bit(dsi->regs + DSI_DPI_IN_FMT, DSI_DPI_IN_FMT_LOOSELY18);

	reg_set_bits(dsi->regs + DSI_DPI_VC, DSI_DPI_VC_NUM_MASK,
		     DSI_DPI_VC_NUM(device->channel));

	reg_clr_bits(dsi->regs + DSI_DPI_IN_POL,
		     DSI_DPI_IN_POL_DE | DSI_DPI_IN_POL_SHUTDOWN | DSI_DPI_IN_POL_COLORM);

	polarity = DSI_DPI_IN_POL_VSYNC | DSI_DPI_IN_POL_HSYNC;

	if (mode->flags & DRM_MODE_FLAG_PVSYNC)
		polarity &= ~DSI_DPI_IN_POL_VSYNC;
	if (mode->flags & DRM_MODE_FLAG_PHSYNC)
		polarity &= ~DSI_DPI_IN_POL_HSYNC;

	reg_set_bits(dsi->regs + DSI_DPI_IN_POL,
		     DSI_DPI_IN_POL_VSYNC | DSI_DPI_IN_POL_HSYNC, polarity);
}

static const u32 dsi_min_lbccs[] = {10, 5, 4, 3};

static inline u32 artinchip_dsi_get_min_lbcc(u32 lane_num)
{
	return dsi_min_lbccs[lane_num - 1];
}

/* Convert a pixel count to lane byte clock cycles. */
static u32 artinchip_dsi_get_pixels_lbcc(struct artinchip_dsi *dsi,
					 const struct drm_display_mode *mode,
					 unsigned long mode_flags, u32 pixels)
{
	struct mipi_dsi_device *device = dsi->device;
	u32 lanes = device->lanes;
	u32 lane_mbps, minimum_lbcc, frac;
	u64 lbcc;
	int bpp;

	if (mode_flags & MIPI_DSI_MODE_VIDEO_BURST) {
		lane_mbps = dsi->phy_opts.mipi_dphy.hs_clk_rate / 1000000;

		lbcc = (u64)pixels * lane_mbps * 1000L / 8;

		frac = lbcc % mode->clock;
		lbcc = lbcc / mode->clock;
		if (frac)
			lbcc++;
	} else {
		bpp = mipi_dsi_pixel_format_to_bpp(device->format);
		if (bpp < 0) {
			dev_err(dsi->dev, "failed to get bpp\n");
			return 0;
		}

		lbcc = (u64)pixels * bpp / (8 * lanes);
	}

	minimum_lbcc = artinchip_dsi_get_min_lbcc(lanes);

	if (lbcc < minimum_lbcc)
		lbcc = minimum_lbcc;

	return (u32)lbcc;
}

static void artinchip_video_mode_config(struct artinchip_dsi *dsi,
			const struct drm_display_mode *mode, unsigned long mode_flags)
{
	u32 hdisplay = mode->hdisplay;
	u32 hbp = mode->htotal - mode->hsync_end;
	u32 hsync = mode->hsync_end - mode->hsync_start;

	u32 vdisplay = mode->vdisplay;
	u32 vbp = mode->vtotal - mode->vsync_end;
	u32 vfp = mode->vsync_start - mode->vdisplay;
	u32 vsync = mode->vsync_end - mode->vsync_start;

	u32 htotal = mode->htotal;
	u32 val = 0;
	u32 lbcc;

	if (dsi->is_bonded) {
		htotal -= hdisplay / 2;
		hdisplay /= 2;
	}

	if (mode_flags & MIPI_DSI_MODE_VIDEO_BURST)
		val = DSI_MODE_VIDEO_BURST;
	else if (mode_flags & MIPI_DSI_MODE_VIDEO_SYNC_PULSE)
		val = DSI_MODE_VIDEO_PULSE;
	else
		val = DSI_MODE_VIDEO_EVENT;

	reg_set_bits(dsi->regs + DSI_VID_MODE_CFG, DSI_VID_MODE_CFG_TYPE_MASK,
		     DSI_VID_MODE_CFG_TYPE(val));
	reg_set_bit(dsi->regs + DSI_VID_MODE_CFG, DSI_VID_MODE_CFG_LP_EN_VSA);
	reg_set_bit(dsi->regs + DSI_VID_MODE_CFG, DSI_VID_MODE_CFG_LP_EN_VBP);
	reg_set_bit(dsi->regs + DSI_VID_MODE_CFG, DSI_VID_MODE_CFG_LP_EN_VFP);
	reg_set_bit(dsi->regs + DSI_VID_MODE_CFG, DSI_VID_MODE_CFG_LP_EN_VACT);
	reg_set_bit(dsi->regs + DSI_VID_MODE_CFG, DSI_VID_MODE_CFG_LP_EN_HBP);
	reg_set_bit(dsi->regs + DSI_VID_MODE_CFG, DSI_VID_MODE_CFG_LP_EN_HFP);

	if (mode_flags & MIPI_DSI_CLOCK_NON_CONTINUOUS) {
		reg_clr_bit(dsi->regs + DSI_PHY_CFG, DSI_PHY_CFG_HSCLK_REQ);
		udelay(5);
		reg_set_bit(dsi->regs + DSI_PHY_CFG, DSI_PHY_CFG_AUTO_CLK_EN);
		udelay(5);
	}

	if (mode_flags & MIPI_DSI_MODE_NO_EOT_PACKET)
		reg_clr_bits(dsi->regs + DSI_CTL,
			     DSI_CTL_PKG_CFG_EOTP_RX_EN | DSI_CTL_PKG_CFG_EOTP_TX_EN);
	else
		reg_set_bits(dsi->regs + DSI_CTL,
			     DSI_CTL_PKG_CFG_EOTP_RX_EN | DSI_CTL_PKG_CFG_EOTP_TX_EN,
			     DSI_CTL_PKG_CFG_EOTP_RX_EN | DSI_CTL_PKG_CFG_EOTP_TX_EN);

	reg_clr_bit(dsi->regs + DSI_VID_MODE_CFG, DSI_VID_MODE_CFG_FRAME_BTA_ACK_EN);
	reg_set_bit(dsi->regs + DSI_VID_MODE_CFG, DSI_VID_MODE_CFG_CMD_LPTX_FORCE);

	reg_write(dsi->regs + DSI_VID_PKG_SIZE, hdisplay);
	reg_write(dsi->regs + DSI_VID_CHK_NUM, 1);
	reg_write(dsi->regs + DSI_VID_NULL_SIZE, 0);

	lbcc = artinchip_dsi_get_pixels_lbcc(dsi, mode, mode_flags, hsync);
	reg_set_bits(dsi->regs + DSI_VID_HINACT_TIME,
		     DSI_VID_HSA_TIME_MASK, DSI_VID_HSA_TIME(lbcc));

	lbcc = artinchip_dsi_get_pixels_lbcc(dsi, mode, mode_flags, hbp);
	reg_set_bits(dsi->regs + DSI_VID_HINACT_TIME,
		     DSI_VID_HBP_TIME_MASK, DSI_VID_HBP_TIME(lbcc));

	lbcc = artinchip_dsi_get_pixels_lbcc(dsi, mode, mode_flags, htotal);
	reg_write(dsi->regs + DSI_VID_HT_TIME, lbcc);

	reg_set_bits(dsi->regs + DSI_VID_VACT_LINE,
		     DSI_VID_VSA_LINE_MASK, DSI_VID_VSA_LINE(vsync));
	reg_set_bits(dsi->regs + DSI_VID_VBLANK_LINE,
		     DSI_VID_VBP_TIME_MASK, DSI_VID_VBP_TIME(vbp));
	reg_set_bits(dsi->regs + DSI_VID_VBLANK_LINE,
		     DSI_VID_VFP_LINE_MASK, DSI_VID_VFP_LINE(vfp));
	reg_set_bits(dsi->regs + DSI_VID_VACT_LINE,
		     DSI_VID_VACT_TIME_MASK, DSI_VID_VACT_TIME(vdisplay));
}

static void artinchip_dsi_command_setup(struct artinchip_dsi *dsi,
						struct drm_display_mode *mode)
{
	reg_set_bit(dsi->regs + DSI_CTL, DSI_CTL_DSI_MODE);
	reg_write(dsi->regs + DSI_EDPI_CMD_SIZE, mode->hdisplay);
	reg_write(dsi->regs + DSI_CMD_MODE_CFG, DSI_CMD_MODE_CFG_PKG_TX_MODE_ALL);

	reg_clr_bit(dsi->regs + DSI_CMD_MODE_CFG, DSI_CMD_MODE_CFG_ACK_REQ_EN);
	reg_clr_bit(dsi->regs + DSI_CMD_MODE_CFG, DSI_CMD_MODE_CFG_TE_EN);
}

static void artinchip_dsi_start_video(struct artinchip_dsi *dsi,
		const struct drm_display_mode *mode, unsigned long mode_flags)
{
	reg_clr_bit(dsi->regs + DSI_CMD_MODE_CFG, DSI_CMD_MODE_CFG_DCS_LW);

	if (mode_flags & MIPI_DSI_MODE_VIDEO) {
		reg_clr_bit(dsi->regs + DSI_CTL, DSI_CTL_DSI_MODE);
		reg_clr_bit(dsi->regs + DSI_CTL, DSI_CTL_PKG_CFG_BTA_EN);

		artinchip_video_mode_config(dsi, mode, mode_flags);
	}
}

static const u8 dsi_burst_div[DSI_MAX_LANE_NUM][MIPI_DSI_FMT_RGB565 + 1] = {
	/* [RGB888] [RGB666] [RGB666P] [RGB565] */
	{ 28, 28, 21, 18 },	/* 1 lane  */
	{ 14, 14, 10,  9 },	/* 2 lanes */
	{  9,  9,  7,  6 },	/* 3 lanes */
	{  7,  7,  5,  5 },	/* 4 lanes */
};

static void artinchip_dsi_get_phy_config(struct artinchip_dsi *dsi,
					 unsigned long pixel_clock,
					 unsigned long mode_flags)
{
	struct mipi_dsi_device *device = dsi->device;
	struct phy_configure_opts_mipi_dphy *cfg = &dsi->phy_opts.mipi_dphy;
	u64 hs_clk_rate;

	if (mode_flags & MIPI_DSI_MODE_VIDEO_BURST) {
		hs_clk_rate = (u64)pixel_clock *
			      dsi_burst_div[device->lanes - 1][device->format];
		phy_mipi_dphy_get_default_config_for_hsclk(hs_clk_rate,
							   device->lanes, cfg);
		return;
	}

	phy_mipi_dphy_get_default_config(pixel_clock,
			mipi_dsi_pixel_format_to_bpp(device->format),
			device->lanes, cfg);
}

static int artinchip_dsi_enable_hw(struct artinchip_dsi *dsi,
				   struct drm_display_mode *mode,
				   unsigned long mode_flags)
{
	struct phy_configure_opts_mipi_dphy *cfg = &dsi->phy_opts.mipi_dphy;
	int ret;

	DRM_DEBUG_ATOMIC("MIPI-DSI Encoder (%d) Enable\n", dsi->id);

	artinchip_dsi_get_phy_config(dsi, mode->clock * 1000, mode_flags);

	cfg->ln_assign = dsi->ln_assign;
	cfg->ln_polrs = dsi->ln_polrs;
	cfg->clk_inv = dsi->clk_inv;

	DRM_DEBUG_ATOMIC("MIPI-DSI sclk (%ld)\n", cfg->hs_clk_rate);
	clk_set_rate(dsi->sclk, cfg->hs_clk_rate);
	clk_set_rate(dsi->pclk, mode->clock * 1000);

	ret = reset_control_deassert(dsi->reset);
	if (ret) {
		DRM_ERROR("Couldn't deassert DSI reset\n");
		return ret;
	}

	ret = clk_prepare_enable(dsi->mclk);
	if (ret) {
		DRM_ERROR("Couldn't enable DSI mclk\n");
		reset_control_assert(dsi->reset);
		return ret;
	}

	pinctrl_pm_select_default_state(dsi->dev);

	artinchip_dsi_host_init(dsi, mode_flags);
	phy_init(dsi->dphy);

	artinchip_dsi_host_reset(dsi);
	phy_set_mode(dsi->dphy, PHY_MODE_MIPI_DPHY);
	phy_configure(dsi->dphy, &dsi->phy_opts);
	phy_power_on(dsi->dphy);

	artinchip_dsi_adjust_phy_config(dsi);
	artinchip_dsi_stop_hs_clk(dsi);

	artinchip_dsi_dpi_config(dsi, mode);
	artinchip_dsi_command_setup(dsi, mode);

	return 0;
}

static void artinchip_dsi_disable_hw(struct artinchip_dsi *dsi)
{
	phy_power_off(dsi->dphy);
	phy_exit(dsi->dphy);

	clk_disable_unprepare(dsi->mclk);
	reset_control_assert(dsi->reset);

	pinctrl_pm_select_sleep_state(dsi->dev);
}

static int artinchip_dsi_splash_handover_clk(struct artinchip_dsi *dsi)
{
	int ret;

	ret = reset_control_deassert(dsi->reset);
	if (ret) {
		DRM_ERROR("Couldn't deassert DSI reset\n");
		return ret;
	}

	ret = clk_prepare_enable(dsi->mclk);
	if (ret) {
		DRM_ERROR("Couldn't enable DSI mclk\n");
		return ret;
	}

	return 0;
}

static int artinchip_dsi_splash_handover(struct drm_encoder *encoder)
{
	struct artinchip_dsi *dsi = encoder_to_dsi(encoder);

	artinchip_dsi_splash_handover_clk(dsi);

	if (dsi->slave)
		artinchip_dsi_splash_handover_clk(dsi->slave);

	return drm_panel_splash_handover(dsi->panel);
}

static void artinchip_dsi_encoder_enable(struct drm_encoder *encoder)
{
	struct drm_display_mode *mode = &encoder->crtc->state->adjusted_mode;
	struct artinchip_dsi *dsi = encoder_to_dsi(encoder);
	struct mipi_dsi_device *device = dsi->device;
	unsigned long mode_flags = device->mode_flags;

	artinchip_dsi_enable_hw(dsi, mode, mode_flags);

	if (dsi->slave)
		artinchip_dsi_enable_hw(dsi->slave, mode, mode_flags);

	if (dsi->panel) {
		drm_panel_prepare(dsi->panel);
		drm_panel_enable(dsi->panel);
	}

	artinchip_dsi_start_hs_clk(dsi);
	artinchip_dsi_start_video(dsi, mode, mode_flags);

	if (dsi->slave) {
		artinchip_dsi_start_hs_clk(dsi->slave);
		artinchip_dsi_start_video(dsi->slave, mode, mode_flags);
	}
}

static void artinchip_dsi_encoder_disable(struct drm_encoder *encoder)
{
	struct artinchip_dsi *dsi = encoder_to_dsi(encoder);

	DRM_DEBUG_ATOMIC("MIPI-DSI Encoder Disable\n");

	if (dsi->panel) {
		drm_panel_disable(dsi->panel);
		drm_panel_unprepare(dsi->panel);
	}

	if (dsi->slave) {
		artinchip_dsi_stop_hs_clk(dsi->slave);
		artinchip_dsi_disable_hw(dsi->slave);
	}

	artinchip_dsi_stop_hs_clk(dsi);
	artinchip_dsi_disable_hw(dsi);
}

static const struct drm_encoder_helper_funcs artinchip_dsi_encoder_funcs = {
	.enable = artinchip_dsi_encoder_enable,
	.disable = artinchip_dsi_encoder_disable,
	.splash_handover = artinchip_dsi_splash_handover,
};

static void artinchip_connector_destroy(struct drm_connector *connector)
{
	drm_connector_cleanup(connector);
}

static const struct drm_connector_funcs artinchip_connector_funcs = {
	.fill_modes = drm_helper_probe_single_connector_modes,
	.destroy = artinchip_connector_destroy,
	.reset = drm_atomic_helper_connector_reset,
	.atomic_duplicate_state = drm_atomic_helper_connector_duplicate_state,
	.atomic_destroy_state = drm_atomic_helper_connector_destroy_state,
};

static int artinchip_conn_get_modes(struct drm_connector *connector)
{
	struct artinchip_dsi *dsi = connector_to_dsi(connector);
	struct drm_panel *panel = dsi->panel;

	return drm_panel_get_modes(panel, connector);
}

static const struct drm_connector_helper_funcs artinchip_conn_helper_funcs = {
	.get_modes    = artinchip_conn_get_modes,
};

static void artinchip_dsi_of_property_parse(struct artinchip_dsi *dsi,
							struct device_node *np)
{
	u32 lane_assignments[DSI_MAX_LANE_NUM] = { 0, 1, 2, 3 };
	u32 lane_polarities[DSI_MAX_LANE_NUM] = { 0, 0, 0, 0 };
	u32 ln_assign = 0;
	u32 ln_polrs = 0;
	int num_lanes, i;

	if (of_property_read_u32(np, "dsi,lp-rate", (u32 *)&dsi->lp_rate))
		dsi->lp_rate = 10000000; /* defalut 10MHz */

	dsi->clk_inv = of_property_read_bool(np, "data-clk-inverse");

	num_lanes = of_property_count_u32_elems(np, "data-lanes");
	if (num_lanes > 0 && num_lanes <= DSI_MAX_LANE_NUM) {
		of_property_read_u32_array(np, "data-lanes",
				lane_assignments, num_lanes);
		of_property_read_u32_array(np, "lane-polarities",
				lane_polarities, num_lanes);
	} else {
		num_lanes = DSI_MAX_LANE_NUM;
		dev_dbg(dsi->dev,
			"failed to find data lane assignments, using default\n");
	}

	 /* Convert into register format */
	for (i = 0 ; i < num_lanes; i++) {
		ln_assign |= lane_assignments[i] << (DSI_LN_ASSIGN_WIDTH * i);
		ln_polrs |= lane_polarities[i] << lane_assignments[i];
	}

	dsi->ln_assign = ln_assign;
	dsi->ln_polrs = ln_polrs;
}

static int artinchip_dsi_bind(struct device *dev, struct device *master, void *data)
{
	struct artinchip_dsi *dsi = dev_get_drvdata(dev);
	struct device_node *np = dev->of_node;
	struct drm_device *drm_dev = data;
	struct drm_encoder *encoder;
	struct drm_connector *connector;
	struct drm_panel *panel;
	struct drm_bridge *bridge;
	int ret;

	/* Slave DSI: only parse DT properties, no encoder/connector */
	if (dsi->is_bonded && !dsi->slave) {
		artinchip_dsi_of_property_parse(dsi, np);
		DRM_DEBUG_DRIVER("ArtInChip MIPI-DSI slave bound\n");
		return 0;
	}

	ret = drm_of_find_panel_or_bridge(np, 1, 0, &panel, &bridge);
	if (ret) {
		DRM_DEV_ERROR(dev, "No panel found\n");
		return ret;
	}

	dsi->panel = panel;
	encoder = &dsi->encoder;

	encoder->possible_crtcs = drm_of_find_possible_crtcs(drm_dev, np);
	if (encoder->possible_crtcs == 0)
		return -EPROBE_DEFER;

	ret = drm_simple_encoder_init(drm_dev, encoder, DRM_MODE_ENCODER_DSI);
	if (ret < 0) {
		DRM_DEV_ERROR(dev,
			      "Failed to initialize encoder: %d\n", ret);
		return ret;
	}

	drm_encoder_helper_add(encoder, &artinchip_dsi_encoder_funcs);

	connector = &dsi->connector;
	ret = drm_connector_init(drm_dev, connector,
					 &artinchip_connector_funcs,
					 DRM_MODE_CONNECTOR_DSI);
	if (ret) {
		DRM_DEV_ERROR(dev, "Failed to initialize connector\n");
		return ret;
	}

	drm_connector_helper_add(connector, &artinchip_conn_helper_funcs);

	ret = drm_connector_attach_encoder(connector, encoder);
	if (ret) {
		DRM_DEV_ERROR(dev, "Failed to attach encoder\n");
		return ret;
	}

	artinchip_dsi_of_property_parse(dsi, np);

	DRM_DEBUG_DRIVER("ArtInChip MIPI-DSI has been bound\n");

	return 0;
}

static void artinchip_dsi_unbind(struct device *dev, struct device *master,
				void *data)
{
	struct artinchip_dsi *dsi = dev_get_drvdata(dev);

	DRM_ERROR("ArtInChip DSI unbind\n");

	if (dsi->is_bonded && !dsi->slave)
		return;

	drm_connector_cleanup(&dsi->connector);
	drm_encoder_cleanup(&dsi->encoder);
}

static const struct component_ops artinchip_dsi_component_ops = {
	.bind = artinchip_dsi_bind,
	.unbind = artinchip_dsi_unbind,
};

static int artinchip_dsi_host_attach(struct mipi_dsi_host *host,
				     struct mipi_dsi_device *device)
{
	struct artinchip_dsi *dsi = host_to_artinchip_dsi(host);
	struct device *dev = host->dev;
	int ret;

	dsi->device = device;

	if (!!device->lp_rate)
		dsi->lp_rate = device->lp_rate;

	DRM_DEBUG_DRIVER("Attached device %s channel %d\n",
			 device->name, device->channel);

	ret = component_add(dev, &artinchip_dsi_component_ops);
	if (ret)
		return ret;

	return 0;
}

static int artinchip_dsi_host_detach(struct mipi_dsi_host *host,
					struct mipi_dsi_device *device)
{
	struct artinchip_dsi *dsi = host_to_artinchip_dsi(host);
	struct device *dev = host->dev;

	DRM_DEBUG_DRIVER("\n");

	dsi->device = NULL;

	component_del(dev, &artinchip_dsi_component_ops);

	return 0;
}

static int artinchip_dsi_wait_phy_state(struct artinchip_dsi *dsi)
{
	int ret;
	u32 val;

	ret = readl_poll_timeout(dsi->regs + DSI_PHY_STA,
			val, val & DSI_PHY_STA_STOP_STATE_0,
			1000, DSI_TIMEOUT_US);
	if (ret) {
		dev_err(dsi->dev, "Timeout during wait phy stop state 0\n");
		return -EINVAL;
	}

	return ret;
}

static int artinchip_dsi_wait_tx_fifo_empty(struct artinchip_dsi *dsi)
{
	int ret;
	u32 val;

	ret = readl_poll_timeout(dsi->regs + DSI_CMD_PKG_STA,
			val, val & DSI_CMD_PKG_STA_PLD_W_EMPTY,
			1000, DSI_TIMEOUT_US);
	if (ret) {
		dev_err(dsi->dev, "failed to write pld write fifo\n");
		 return -EINVAL;
	}

	return ret;
}

static int artinchip_dsi_wr_pkt(struct artinchip_dsi *dsi,
				     const struct mipi_dsi_packet *pkt)
{
	unsigned int channel = dsi->device->channel;
	const u8 *tx_buf = pkt->payload;
	size_t length = pkt->payload_length;
	u32 val;
	int ret;

	while (length >= 4) {
		val = get_unaligned_le32(tx_buf);
		reg_write(dsi->regs + DSI_GEN_PD_CFG, val);

		tx_buf += 4;
		length -= 4;
	}

	val = 0;
	switch (length) {
	case 3:
		val |= tx_buf[2] << 16;
		fallthrough;
	case 2:
		val |= tx_buf[1] << 8;
		fallthrough;
	case 1:
		val |= tx_buf[0];
		reg_write(dsi->regs + DSI_GEN_PD_CFG, val);
		break;
	}

	ret = artinchip_dsi_wait_phy_state(dsi);
	if (ret)
		return -EINVAL;

	val = (pkt->header[2] << 16) | (pkt->header[1] << 8) |
	      (channel << 6) | pkt->header[0];
	reg_write(dsi->regs + DSI_GEN_PH_CFG, val);

	DRM_DEBUG_DRIVER("Packet: Payload Length(%zu), Data ID(%#x), "
			 "Headr[1](%#x), Headr[2](%#x)\n",
			 pkt->payload_length, pkt->header[0],
			 pkt->header[1], pkt->header[2]);

	ret = artinchip_dsi_wait_tx_fifo_empty(dsi);
	if (ret)
		 return -EINVAL;

	return 0;
}

static int artinchip_dsi_rd_pkt(struct artinchip_dsi *dsi, u8 *buf, u8 rx_len)
{
	int i;
	u32 val;

	mdelay(8);

	for (i = 0; i < rx_len; i++) {
		val = reg_read(dsi->regs + DSI_GEN_PD_CFG);
		buf[i] = val & 0xff;
	}

	return rx_len;
}

static ssize_t artinchip_dsi_transfer(struct mipi_dsi_host *host,
				    const struct mipi_dsi_msg *msg)
{
	struct artinchip_dsi *dsi = host_to_artinchip_dsi(host);
	struct mipi_dsi_packet pkt;
	int ret;

	ret = mipi_dsi_create_packet(&pkt, msg);
	if (ret) {
		dev_err(dsi->dev, "failed to create packet: %d\n", ret);
		return ret;
	}

	if (msg->rx_buf && msg->rx_len > 0) {
		reg_clr_bit(dsi->regs + DSI_CMD_MODE_CFG, DSI_CMD_MODE_CFG_ACK_REQ_EN);
		reg_set_bit(dsi->regs + DSI_CTL, DSI_CTL_PKG_CFG_BTA_EN);
	} else {
		reg_clr_bit(dsi->regs + DSI_CMD_MODE_CFG, DSI_CMD_MODE_CFG_ACK_REQ_EN);
		reg_clr_bit(dsi->regs + DSI_CTL, DSI_CTL_PKG_CFG_BTA_EN);
	}

	ret = artinchip_dsi_wr_pkt(dsi, &pkt);
	if (ret)
		return ret;

	if (msg->rx_buf && msg->rx_len > 0)
		return artinchip_dsi_rd_pkt(dsi, msg->rx_buf, msg->rx_len);

	return pkt.size;
}

static const struct mipi_dsi_host_ops artinchip_dsi_host_ops = {
	.attach = artinchip_dsi_host_attach,
	.detach = artinchip_dsi_host_detach,
	.transfer = artinchip_dsi_transfer,
};

static int artinchip_dsi_host_register(struct artinchip_dsi *dsi)
{
	int ret;

	if (!dsi->host_registered) {
		dsi->host.dev = dsi->dev;
		dsi->host.ops = &artinchip_dsi_host_ops;
		ret = mipi_dsi_host_register(&dsi->host);
		if (ret < 0)
			return ret;

		dsi->host_registered = true;
	}

	return 0;
}

static void artinchip_dsi_host_unregister(struct artinchip_dsi *dsi)
{
	if (dsi->host_registered) {
		mipi_dsi_host_unregister(&dsi->host);
		dsi->host.dev = NULL;
		dsi->host.ops = NULL;
		dsi->host_registered = false;
	}
}

static int artinchip_dsi_mgr_register(struct artinchip_dsi *dsi)
{
	struct artinchip_dsi_mgr *mgr = &g_dsi_mgr;
	struct artinchip_dsi *master, *slave, *other;
	int ret, other_id;

	if (dsi->id >= DSI_MAX_INSTANCES) {
		dev_err(dsi->dev, "Invalid DSI id %d\n", dsi->id);
		return -EINVAL;
	}

	mgr->dsi[dsi->id] = dsi;

	if (!dsi->is_bonded) {
		ret = artinchip_dsi_host_register(dsi);
		if (ret < 0)
			return ret;
		return 0;
	}

	other_id = (dsi->id == 0) ? 1 : 0;
	other = mgr->dsi[other_id];
	if (!other || !other->is_bonded)
		return 0;

	master = of_property_read_bool(dsi->dev->of_node, "aic,master-dsi")
		 ? dsi : other;
	slave  = (master == dsi) ? other : dsi;

	master->slave = slave;

	ret = artinchip_dsi_host_register(slave);
	if (ret)
	    return ret;

	ret = artinchip_dsi_host_register(master);
	if (ret)
	    return ret;

	return 0;
}

static void artinchip_dsi_mgr_unregister(struct artinchip_dsi *dsi)
{
	struct artinchip_dsi_mgr *mgr = &g_dsi_mgr;

	if (dsi->id >= DSI_MAX_INSTANCES)
		return;

	if (dsi->slave) {
		/* Master: release slave reference */
		dsi->slave = NULL;
	} else {
		/* Slave (or single DSI): check if any master points to us */
		int other_id = (dsi->id == 0) ? 1 : 0;
		struct artinchip_dsi *other = mgr->dsi[other_id];

		if (other && other->slave == dsi)
			other->slave = NULL;
	}

	mgr->dsi[dsi->id] = NULL;
}

static int artinchip_dsi_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct artinchip_dsi *dsi;
	struct resource *res;
	int ret;

	dsi = devm_kzalloc(&pdev->dev, sizeof(*dsi), GFP_KERNEL);
	if (!dsi)
		return -ENOMEM;

	dsi->dev = dev;
	dev_set_drvdata(dev, dsi);

	dsi->id = of_alias_get_id(dev->of_node, "dsi");
	if (dsi->id < 0) {
		dev_err(dev, "Failed to get DSI alias id\n");
		return -EINVAL;
	}

	dsi->is_bonded = of_property_read_bool(dev->of_node, "aic,dual-dsi-mode");
	if (dsi->is_bonded && of_property_read_bool(dev->of_node, "aic,master-dsi"))
		dsi->slave = NULL; /* master, slave pointer set by Manager */

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	dsi->regs = devm_ioremap_resource(dev, res);
	if (IS_ERR(dsi->regs))
		return PTR_ERR(dsi->regs);

	dsi->mclk = devm_clk_get(dev, "dsi");
	if (IS_ERR(dsi->mclk)) {
		dev_err(dev, "Couldn't get dsi clock\n");
		return PTR_ERR(dsi->mclk);
	}

	dsi->sclk = devm_clk_get(dev, "sclk");
	if (IS_ERR(dsi->sclk)) {
		dev_err(dev, "Couldn't get sclk clock\n");
		return PTR_ERR(dsi->sclk);
	}

	dsi->pclk = devm_clk_get(dev, "pix");
	if (IS_ERR(dsi->pclk)) {
		dev_err(dev, "Couldn't get pix clock\n");
		return PTR_ERR(dsi->pclk);
	}

	dsi->reset = devm_reset_control_get(dev, "dsi");
	if (IS_ERR(dsi->reset)) {
		dev_err(dev, "Couldn't get reset line\n");
		return PTR_ERR(dsi->reset);
	}

	dsi->dphy = devm_phy_get(dev, "dphy");
	if (IS_ERR(dsi->dphy)) {
		dev_err(dev, "Couldn't get the MIPI D-PHY\n");
		return PTR_ERR(dsi->dphy);
	}

	ret = artinchip_dsi_mgr_register(dsi);
	if (ret < 0) {
		dev_err(dev, "Failed to register mipi dsi host for DSI %d: %d\n",
			dsi->id, ret);
		return ret;
	}

	DRM_DEBUG_DRIVER("ArtInChip MIPI-DSI has been probed\n");
	return 0;
}

static int artinchip_dsi_remove(struct platform_device *pdev)
{
	struct artinchip_dsi *dsi = platform_get_drvdata(pdev);

	artinchip_dsi_host_unregister(dsi);
	artinchip_dsi_mgr_unregister(dsi);
	return 0;
}

static ssize_t dsi_show(struct device *dev,
			struct device_attribute *attr, char *buf)
{
	struct artinchip_dsi *dsi = dev_get_drvdata(dev);

	return sysfs_emit(buf,
			  "ln_assign:0x%x\n"
			  "ln_polrs:0x%x\n"
			  "clk_inv:0x%x\n"
			  "mode_flags:0x%lx\n",
			  dsi->ln_assign, dsi->ln_polrs, dsi->clk_inv,
			  dsi->device->mode_flags);
}

static ssize_t dsi_store(struct device *dev,
			 struct device_attribute *attr,
			 const char *buf, size_t count)
{
	struct artinchip_dsi *dsi = dev_get_drvdata(dev);
	unsigned int ln_assign, ln_polrs, clk_inv;
	unsigned long mode_flags;

	if (sscanf(buf, "%x %x %x %lx",
		   &ln_assign, &ln_polrs, &clk_inv, &mode_flags) != 4)
		return -EINVAL;

	dsi->ln_assign = ln_assign;
	dsi->ln_polrs = ln_polrs;
	dsi->clk_inv = !!clk_inv;
	dsi->device->mode_flags = mode_flags;

	return count;
}
static DEVICE_ATTR_RW(dsi);

static struct attribute *dsi_attrs[] = {
	&dev_attr_dsi.attr,
	NULL,
};
ATTRIBUTE_GROUPS(dsi);

static const struct of_device_id artinchip_mipi_dsi_dt_ids[] = {
	{.compatible = "artinchip,aic-mipi-dsi-v1.2"},
	{ /* sentinel */ },
};
MODULE_DEVICE_TABLE(of, artinchip_mipi_dsi_dt_ids);

struct platform_driver artinchip_dsi_driver = {
	.probe = artinchip_dsi_probe,
	.remove = artinchip_dsi_remove,
	.driver = {
		   .name = "artinchip-mipi-dsi",
		   .of_match_table = of_match_ptr(artinchip_mipi_dsi_dt_ids),
		   .dev_groups = dsi_groups,
	},
};
