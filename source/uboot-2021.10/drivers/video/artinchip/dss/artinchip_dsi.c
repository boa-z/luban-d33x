// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 * Authors:  Zixuan Zhou <zixuan.zhou@artinchip.com>
 */

#include <common.h>
#include <display.h>
#include <dm.h>
#include <dm/device_compat.h>
#include <clk.h>
#include <reset.h>
#include <generic-phy.h>
#include <linux/iopoll.h>
#include <linux/ioport.h>
#include <phy-mipi-dphy.h>
#include <dt-bindings/display/artinchip,aic-disp.h>

#include "artinchip_dsi_reg.h"
#include "artinchip_reg_util.h"
#include "artinchip_com.h"

#define DSI_TIMEOUT_US		100000
#define DSI_LP_RATE_DEFAULT	10000000

enum dsi_vid_mode {
	DSI_MODE_VIDEO_PULSE	= 0,
	DSI_MODE_VIDEO_EVENT	= 1,
	DSI_MODE_VIDEO_BURST	= 2,
};

static const u32 dsi_if_cfg_fmt[DSI_FMT_MAX] = { 0, 0, 1, 2 };
static const u32 dsi_in_fmt_dt[DSI_FMT_MAX] = { 5, 3, 3, 0 };
static const u32 dsi_bits_per_pixel[DSI_FMT_MAX] = { 24, 24, 18, 16 };

struct aic_dsi_priv {
	/* di_funcs must be the first member */
	struct di_funcs funcs;
	struct udevice *dev;
	void __iomem *regs;
	struct reset_ctl reset;
	struct clk mclk;
	struct clk sclk;
	struct clk pclk;
	struct phy phy;
	struct phy_configure_opts_mipi_dphy phy_opts;
	struct aic_panel *panel;
	struct panel_dsi *dsi;
	struct fb_videomode vm;
	ulong sclk_rate;
	ulong pix_rate;
	ulong lp_rate;
	u32 vc;
	u32 ln_assign;
	u32 ln_polrs;
	bool clk_inv;
};
static struct aic_dsi_priv *g_aic_dsi_priv;

static struct aic_dsi_priv *aic_dsi_request_drvdata(void)
{
	return g_aic_dsi_priv;
}

static void aic_dsi_release_drvdata(void)
{
}

static int aic_dsi_parse_dt(struct aic_dsi_priv *priv, struct udevice *dev)
{
	ofnode np = dev_ofnode(dev);
	u32 lane_assignments[DSI_LANES_MAX_NUM] = { 0, 1, 2, 3 };
	u32 lane_polarities[DSI_LANES_MAX_NUM] = { 0, 0, 0, 0 };
	u32 ln_assign = 0;
	u32 ln_polrs = 0;
	int len, num_lanes, i;

	if (dev_read_u32(dev, "dsi,lp-rate", (u32 *)&priv->lp_rate))
		priv->lp_rate = DSI_LP_RATE_DEFAULT;

	priv->clk_inv = dev_read_bool(dev, "data-clk-inverse");

	len = ofnode_read_size(np, "data-lanes");
	num_lanes = len > 0 ? len / sizeof(lane_assignments[0]) : 0;
	if (num_lanes > 0 && num_lanes <= DSI_LANES_MAX_NUM) {
		ofnode_read_u32_array(np, "data-lanes", lane_assignments,
				      num_lanes);
		ofnode_read_u32_array(np, "lane-polarities", lane_polarities,
				      num_lanes);
	} else {
		num_lanes = DSI_LANES_MAX_NUM;
		dev_dbg(dev,
			"failed to find data lane assignments, using default\n");
	}

	/* Convert into register format */
	for (i = 0; i < num_lanes; i++) {
		ln_assign |= lane_assignments[i] << (DSI_LN_ASSIGN_WIDTH * i);
		ln_polrs |= lane_polarities[i] << lane_assignments[i];
	}

	priv->ln_assign = ln_assign;
	priv->ln_polrs = ln_polrs;

	return 0;
}

static void aic_dsi_host_init(struct aic_dsi_priv *priv)
{
	struct phy_configure_opts_mipi_dphy *cfg = &priv->phy_opts;
	struct panel_dsi *dsi = priv->dsi;
	u32 div, sclk_mhz;

	reg_set_bit(priv->regs + DSI_CTL, DSI_CTL_EN);

	reg_write(priv->regs + DSI_LANE_CFG, priv->ln_assign);
	reg_set_bits(priv->regs + DSI_ANA_CFG1, DSI_DATA_LANE_POL_MASK,
		     DSI_DATA_LANE_POL(priv->ln_polrs));

	if (priv->clk_inv)
		reg_set_bit(priv->regs + DSI_ANA_CFG1, DSI_DATA_CLK_POL);
	else
		reg_clr_bit(priv->regs + DSI_ANA_CFG1, DSI_DATA_CLK_POL);

	div = cfg->hs_clk_rate / 8 / priv->lp_rate;
	reg_set_bits(priv->regs + DSI_CLK_CFG,
		     DSI_CLK_CFG_TO_DIV_MASK | DSI_CLK_CFG_LP_DIV_MASK,
		     DSI_CLK_CFG_TO_DIV(div) | DSI_CLK_CFG_LP_DIV(div));

	if (dsi->mode & DSI_MOD_NO_EOT_PACKET)
		reg_clr_bits(priv->regs + DSI_CTL,
			     DSI_CTL_PKG_CFG_EOTP_RX_EN |
			     DSI_CTL_PKG_CFG_EOTP_TX_EN);
	else
		reg_set_bits(priv->regs + DSI_CTL,
			     DSI_CTL_PKG_CFG_EOTP_RX_EN |
			     DSI_CTL_PKG_CFG_EOTP_TX_EN,
			     DSI_CTL_PKG_CFG_EOTP_RX_EN |
			     DSI_CTL_PKG_CFG_EOTP_TX_EN);

	reg_clr_bits(priv->regs + DSI_CTL, DSI_CTL_PKG_CFG_BTA_EN);

	reg_set_bits(priv->regs + DSI_CTL,
		     DSI_CTL_PKG_CFG_CRC_RX_EN | DSI_CTL_PKG_CFG_ECC_RX_EN,
		     DSI_CTL_PKG_CFG_CRC_RX_EN | DSI_CTL_PKG_CFG_ECC_RX_EN);

	reg_set_bits(priv->regs + DSI_DPI_LPTX_TIME,
		     DSI_DPI_LPTX_TIME_OUTVACT_MASK |
		     DSI_DPI_LPTX_TIME_INVACT_MASK,
		     DSI_DPI_LPTX_TIME_OUTVACT(64) |
		     DSI_DPI_LPTX_TIME_INVACT(64));

	reg_write(priv->regs + DSI_PHY_RD_TIME, 50);

	sclk_mhz = cfg->hs_clk_rate / 1000000;
	reg_set_bits(priv->regs + DSI_PHY_CLK_TIME,
		     DSI_PHY_CLK_TIME_HS2LP_MASK | DSI_PHY_CLK_TIME_LP2HS_MASK,
		     DSI_PHY_CLK_TIME_HS2LP(DIV_ROUND_UP(sclk_mhz, 30) + 16) |
		     DSI_PHY_CLK_TIME_LP2HS(DIV_ROUND_UP(sclk_mhz * 11, 100) + 18));
	reg_set_bits(priv->regs + DSI_PHY_DATA_TIME,
		     DSI_PHY_DATA_TIME_HS2LP_MASK |
		     DSI_PHY_DATA_TIME_LP2HS_MASK,
		     DSI_PHY_DATA_TIME_HS2LP(DIV_ROUND_UP(sclk_mhz, 40) + 10) |
		     DSI_PHY_DATA_TIME_LP2HS(DIV_ROUND_UP(sclk_mhz * 3, 32) + 14));

	reg_set_bits(priv->regs + DSI_TO_CNT_CFG,
		     DSI_TO_CNT_CFG_HSTX_MASK | DSI_TO_CNT_CFG_LPRX_MASK,
		     DSI_TO_CNT_CFG_HSTX(0) | DSI_TO_CNT_CFG_LPRX(0));

	reg_clr_bits(priv->regs + DSI_PHY_CFG,
		     DSI_PHY_CFG_HSCLK_REQ | DSI_PHY_CFG_AUTO_CLK_EN);
}

static void aic_dsi_host_reset(struct aic_dsi_priv *priv)
{
	reg_set_bit(priv->regs + DSI_PHY_CFG, DSI_PHY_CFG_RST_SHUTDOWNZ);
	udelay(5);

	reg_set_bit(priv->regs + DSI_PHY_CFG, DSI_PHY_CFG_RST_RSTN);
	udelay(5);
}

static void aic_dsi_adjust_phy_config(struct aic_dsi_priv *priv)
{
	reg_set_bits(priv->regs + DSI_PHY_CFG, DSI_PHY_CFG_DATA_LANE_MASK,
		     DSI_PHY_CFG_DATA_LANE(priv->dsi->lane_num - 1));
	udelay(5);

	reg_set_bit(priv->regs + DSI_PHY_CFG, DSI_PHY_CFG_RST_CLK_EN);
}

static int aic_dsi_start_hs_clk(struct aic_dsi_priv *priv)
{
	u32 val;

	if (readl_poll_timeout(priv->regs + DSI_PHY_STA, val,
			       val & DSI_PHY_STA_STOP_STATE_C,
			       DSI_TIMEOUT_US)) {
		dev_err(priv->dev, "Timeout during wait start hs clk\n");
		return -ETIMEDOUT;
	}

	reg_set_bit(priv->regs + DSI_PHY_CFG, DSI_PHY_CFG_HSCLK_REQ);
	return 0;
}

static void aic_dsi_stop_hs_clk(struct aic_dsi_priv *priv)
{
	u32 val;

	reg_clr_bit(priv->regs + DSI_PHY_CFG, DSI_PHY_CFG_HSCLK_REQ);

	if (readl_poll_timeout(priv->regs + DSI_PHY_STA, val,
			       val & DSI_PHY_STA_STOP_STATE_C,
			       DSI_TIMEOUT_US))
		dev_err(priv->dev, "Timeout during wait stop hs clk\n");
}

static void aic_dsi_dpi_config(struct aic_dsi_priv *priv)
{
	struct panel_dsi *dsi = priv->dsi;
	u32 polarity;

	reg_clr_bits(priv->regs + DSI_DPI_IF_CFG,
		     DSI_DPI_IF_CFG_SHUTD | DSI_DPI_IF_CFG_COLORM);
	reg_set_bits(priv->regs + DSI_DPI_IF_CFG, DSI_DPI_IF_CFG_FMT_MASK,
		     DSI_DPI_IF_CFG_FMT(dsi_if_cfg_fmt[dsi->format]));

	reg_set_bits(priv->regs + DSI_DPI_IN_FMT, DSI_DPI_IN_FMT_DT_MASK,
		     DSI_DPI_IN_FMT_DT(dsi_in_fmt_dt[dsi->format]));
	if (dsi->format == DSI_FMT_RGB666)
		reg_set_bit(priv->regs + DSI_DPI_IN_FMT,
			    DSI_DPI_IN_FMT_LOOSELY18);
	else
		reg_clr_bit(priv->regs + DSI_DPI_IN_FMT,
			    DSI_DPI_IN_FMT_LOOSELY18);

	reg_set_bits(priv->regs + DSI_DPI_VC, DSI_DPI_VC_NUM_MASK,
		     DSI_DPI_VC_NUM(priv->vc));

	reg_clr_bits(priv->regs + DSI_DPI_IN_POL,
		     DSI_DPI_IN_POL_DE | DSI_DPI_IN_POL_SHUTDOWN |
		     DSI_DPI_IN_POL_COLORM);

	polarity = DSI_DPI_IN_POL_VSYNC | DSI_DPI_IN_POL_HSYNC;
	if (priv->vm.flag & DISPLAY_FLAGS_VSYNC_HIGH)
		polarity &= ~DSI_DPI_IN_POL_VSYNC;
	if (priv->vm.flag & DISPLAY_FLAGS_HSYNC_HIGH)
		polarity &= ~DSI_DPI_IN_POL_HSYNC;

	reg_set_bits(priv->regs + DSI_DPI_IN_POL,
		     DSI_DPI_IN_POL_VSYNC | DSI_DPI_IN_POL_HSYNC, polarity);
}

static void aic_dsi_video_mode_config(struct aic_dsi_priv *priv,
				      struct fb_videomode *vm)
{
	struct panel_dsi *dsi = priv->dsi;
	u32 hdisplay = vm->xres;
	u32 hbp = vm->left_margin;
	u32 hsync = vm->hsync_len;
	u32 hfp = vm->right_margin;
	u32 vdisplay = vm->yres;
	u32 vbp = vm->upper_margin;
	u32 vfp = vm->lower_margin;
	u32 vsync = vm->vsync_len;
	u32 htotal = hdisplay + hbp + hsync + hfp;
	u32 bpp = dsi_bits_per_pixel[dsi->format];
	u32 lanes = dsi->lane_num;
	u32 val;

	if (dsi->mode & DSI_MOD_VID_BURST)
		val = DSI_MODE_VIDEO_BURST;
	else if (dsi->mode & DSI_MOD_VID_PULSE)
		val = DSI_MODE_VIDEO_PULSE;
	else
		val = DSI_MODE_VIDEO_EVENT;

	reg_set_bits(priv->regs + DSI_VID_MODE_CFG, DSI_VID_MODE_CFG_TYPE_MASK,
		     DSI_VID_MODE_CFG_TYPE(val));
	reg_set_bit(priv->regs + DSI_VID_MODE_CFG, DSI_VID_MODE_CFG_LP_EN_VSA);
	reg_set_bit(priv->regs + DSI_VID_MODE_CFG, DSI_VID_MODE_CFG_LP_EN_VBP);
	reg_set_bit(priv->regs + DSI_VID_MODE_CFG, DSI_VID_MODE_CFG_LP_EN_VFP);
	reg_set_bit(priv->regs + DSI_VID_MODE_CFG, DSI_VID_MODE_CFG_LP_EN_VACT);
	reg_set_bit(priv->regs + DSI_VID_MODE_CFG, DSI_VID_MODE_CFG_LP_EN_HBP);

	if (dsi->mode & DSI_MOD_VID_BURST)
		reg_set_bit(priv->regs + DSI_VID_MODE_CFG,
			    DSI_VID_MODE_CFG_LP_EN_HFP);
	else
		reg_clr_bit(priv->regs + DSI_VID_MODE_CFG,
			    DSI_VID_MODE_CFG_LP_EN_HFP);

	if (dsi->mode & DSI_CLOCK_NON_CONTINUOUS) {
		reg_clr_bit(priv->regs + DSI_PHY_CFG, DSI_PHY_CFG_HSCLK_REQ);
		udelay(5);
		reg_set_bit(priv->regs + DSI_PHY_CFG,
			    DSI_PHY_CFG_AUTO_CLK_EN);
		udelay(5);
	}

	reg_clr_bit(priv->regs + DSI_VID_MODE_CFG,
		    DSI_VID_MODE_CFG_FRAME_BTA_ACK_EN);
	reg_set_bit(priv->regs + DSI_VID_MODE_CFG,
		    DSI_VID_MODE_CFG_CMD_LPTX_FORCE);

	reg_write(priv->regs + DSI_VID_PKG_SIZE, hdisplay);
	reg_write(priv->regs + DSI_VID_CHK_NUM, 1);
	reg_write(priv->regs + DSI_VID_NULL_SIZE, 0);

	reg_set_bits(priv->regs + DSI_VID_HINACT_TIME, DSI_VID_HSA_TIME_MASK,
		     DSI_VID_HSA_TIME(hsync * bpp / (8 * lanes)));
	reg_set_bits(priv->regs + DSI_VID_HINACT_TIME, DSI_VID_HBP_TIME_MASK,
		     DSI_VID_HBP_TIME(hbp * bpp / (8 * lanes)));
	reg_write(priv->regs + DSI_VID_HT_TIME, htotal * bpp / (8 * lanes));

	reg_set_bits(priv->regs + DSI_VID_VACT_LINE, DSI_VID_VSA_LINE_MASK,
		     DSI_VID_VSA_LINE(vsync));
	reg_set_bits(priv->regs + DSI_VID_VBLANK_LINE, DSI_VID_VBP_TIME_MASK,
		     DSI_VID_VBP_TIME(vbp));
	reg_set_bits(priv->regs + DSI_VID_VBLANK_LINE, DSI_VID_VFP_LINE_MASK,
		     DSI_VID_VFP_LINE(vfp));
	reg_set_bits(priv->regs + DSI_VID_VACT_LINE, DSI_VID_VACT_TIME_MASK,
		     DSI_VID_VACT_TIME(vdisplay));
}

/* Switch to command mode, ready to send DCS commands */
static void aic_dsi_enter_cmd_mode(struct aic_dsi_priv *priv)
{
	u32 edpi_cmd_size;

	reg_set_bit(priv->regs + DSI_CTL, DSI_CTL_DSI_MODE);

	edpi_cmd_size = (priv->vm.xres < DSI_MAX_EDPI_CMD_SIZE) ?
			priv->vm.xres : DSI_MAX_EDPI_CMD_SIZE;

	reg_write(priv->regs + DSI_EDPI_CMD_SIZE, edpi_cmd_size);
	reg_write(priv->regs + DSI_CMD_MODE_CFG,
		  DSI_CMD_MODE_CFG_PKG_TX_MODE_ALL);

	reg_clr_bit(priv->regs + DSI_CMD_MODE_CFG,
		    DSI_CMD_MODE_CFG_ACK_REQ_EN);
	reg_clr_bit(priv->regs + DSI_CMD_MODE_CFG, DSI_CMD_MODE_CFG_TE_EN);
}

/* Switch to video mode and start the pixel stream */
static void aic_dsi_start_video(struct aic_dsi_priv *priv,
				struct fb_videomode *vm)
{
	reg_clr_bit(priv->regs + DSI_CMD_MODE_CFG, DSI_CMD_MODE_CFG_DCS_LW);
	reg_clr_bit(priv->regs + DSI_CTL, DSI_CTL_DSI_MODE);
	reg_clr_bit(priv->regs + DSI_CTL, DSI_CTL_PKG_CFG_BTA_EN);

	aic_dsi_video_mode_config(priv, vm);
}

static int aic_dsi_wait_phy_state(struct aic_dsi_priv *priv)
{
	u32 val;

	if (readl_poll_timeout(priv->regs + DSI_PHY_STA, val,
			       val & DSI_PHY_STA_STOP_STATE_0,
			       DSI_TIMEOUT_US)) {
		dev_err(priv->dev, "Timeout during wait phy stop state 0\n");
		return -ETIMEDOUT;
	}

	return 0;
}

static int aic_dsi_wait_tx_fifo_empty(struct aic_dsi_priv *priv)
{
	u32 val;

	if (readl_poll_timeout(priv->regs + DSI_CMD_PKG_STA, val,
			       val & DSI_CMD_PKG_STA_PLD_W_EMPTY,
			       DSI_TIMEOUT_US)) {
		dev_err(priv->dev, "failed to write pld write fifo\n");
		return -ETIMEDOUT;
	}

	return 0;
}

static s32 aic_dsi_send_cmd(u32 dt, const u8 *data, u32 len)
{
	struct aic_dsi_priv *priv = aic_dsi_request_drvdata();
	u32 val = (dt & 0x3f) | ((priv->vc & 0x3) << 6);
	int i, j, ret;

	/* Long packets carry the whole payload, short ones pack it in header */
	if (len > 2) {
		for (i = 0; i < len; i += 4) {
			u32 pd = 0;

			for (j = 0; j < 4 && i + j < len; j++)
				pd |= data[i + j] << (8 * j);

			reg_write(priv->regs + DSI_GEN_PD_CFG, pd);
		}

		val |= (len & 0xff) << 8;
		val |= ((len >> 8) & 0xff) << 16;
	} else if (len == 2) {
		val |= data[0] << 8;
		val |= data[1] << 16;
	} else if (len == 1) {
		val |= data[0] << 8;
	}

	ret = aic_dsi_wait_phy_state(priv);
	if (ret)
		goto out;

	reg_write(priv->regs + DSI_GEN_PH_CFG, val);

	ret = aic_dsi_wait_tx_fifo_empty(priv);

out:
	aic_dsi_release_drvdata();
	return ret;
}

static int aic_dsi_clk_enable(void)
{
	struct aic_dsi_priv *priv = aic_dsi_request_drvdata();
	int ret;

	if (priv->sclk_rate) {
		ret = clk_set_rate(&priv->sclk, priv->sclk_rate);
		if (ret)
			debug("Failed to set DSI sclk rate %lu\n",
			      priv->sclk_rate);

		ret = clk_set_rate(&priv->pclk, priv->pix_rate);
		if (ret)
			debug("Failed to set DSI pixclk %lu\n", priv->pix_rate);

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
		aic_dsi_release_drvdata();
		return ret;
	}

	ret = clk_enable(&priv->mclk);
	if (ret) {
		debug("Couldn't enable mclk\n");
		aic_dsi_release_drvdata();
		return ret;
	}

	aic_dsi_release_drvdata();
	return 0;
}

static int aic_dsi_clk_disable(void)
{
	struct aic_dsi_priv *priv = aic_dsi_request_drvdata();
	int ret;

	ret = reset_assert(&priv->reset);
	if (ret) {
		debug("Couldn't assert\n");
		aic_dsi_release_drvdata();
		return ret;
	}

	ret = clk_disable(&priv->mclk);
	if (ret) {
		debug("Couldn't disable mclk\n");
		aic_dsi_release_drvdata();
		return ret;
	}

	aic_dsi_release_drvdata();
	return 0;
}

static int aic_dsi_enable(void)
{
	struct aic_dsi_priv *priv = aic_dsi_request_drvdata();
	struct panel_dsi *dsi = priv->dsi;
	u32 bpp = dsi_bits_per_pixel[dsi->format];
	int ret;

	ret = phy_mipi_dphy_get_default_config(priv->vm.pixclock, bpp,
					       dsi->lane_num, &priv->phy_opts);
	if (ret) {
		dev_err(priv->dev, "Failed to get DPHY default config\n");
		aic_dsi_release_drvdata();
		return ret;
	}

	priv->phy_opts.ln_assign = priv->ln_assign;
	priv->phy_opts.ln_polrs = priv->ln_polrs;
	priv->phy_opts.clk_inv = priv->clk_inv;

	aic_dsi_host_init(priv);

	ret = generic_phy_init(&priv->phy);
	if (ret) {
		dev_err(priv->dev, "Couldn't init DSI PHY: %d\n", ret);
		aic_dsi_release_drvdata();
		return ret;
	}

	aic_dsi_host_reset(priv);

	ret = generic_phy_configure(&priv->phy, &priv->phy_opts);
	if (ret) {
		dev_err(priv->dev, "Couldn't configure DSI PHY: %d\n", ret);
		aic_dsi_release_drvdata();
		return ret;
	}

	ret = generic_phy_power_on(&priv->phy);
	if (ret) {
		dev_err(priv->dev, "Couldn't power on DSI PHY: %d\n", ret);
		aic_dsi_release_drvdata();
		return ret;
	}

	aic_dsi_adjust_phy_config(priv);
	aic_dsi_stop_hs_clk(priv);

	aic_dsi_dpi_config(priv);
	aic_dsi_enter_cmd_mode(priv);

	aic_dsi_release_drvdata();
	return 0;
}

static int aic_dsi_pixclk2mclk(ulong pixclk)
{
	struct aic_dsi_priv *priv = aic_dsi_request_drvdata();
	struct panel_dsi *dsi = priv->dsi;

	debug("Current pix-clk is %lu\n", pixclk);
	priv->pix_rate = pixclk;

	if (dsi->lane_num > 0 && dsi->lane_num <= DSI_LANES_MAX_NUM) {
		priv->sclk_rate = pixclk * dsi_bits_per_pixel[dsi->format] /
				  dsi->lane_num;
	} else {
		debug("Invalid lane number %u\n", dsi->lane_num);
		priv->sclk_rate = pixclk * dsi_bits_per_pixel[DSI_FMT_RGB888] / 4;
	}

	aic_dsi_release_drvdata();
	return 0;
}

static int aic_dsi_set_videomode(struct fb_videomode *vm, int enable)
{
	struct aic_dsi_priv *priv = aic_dsi_request_drvdata();
	int ret = 0;

	if (vm)
		priv->vm = *vm;

	if (enable) {
		ret = aic_dsi_start_hs_clk(priv);
		if (!ret)
			aic_dsi_start_video(priv, &priv->vm);
	} else {
		aic_dsi_enter_cmd_mode(priv);
	}

	aic_dsi_release_drvdata();
	return ret;
}

static int aic_dsi_attach_panel(struct aic_panel *panel)
{
	struct aic_dsi_priv *priv = aic_dsi_request_drvdata();

	if (ofnode_read_u32(dev_ofnode(panel->dev), "reg", &priv->vc))
		priv->vc = 0;

	priv->panel = panel;
	priv->dsi = panel->dsi;
	panel->funcs->get_video_mode(panel, &priv->vm);

	return 0;
}

/* dsi0 and dsi1 both probe into g_aic_dsi_priv; point it at @self */
static s32 dsi_select(struct di_funcs *self)
{
	g_aic_dsi_priv = container_of(self, struct aic_dsi_priv, funcs);
	return 0;
}

static int init_module_funcs(struct udevice *dev)
{
	struct aic_dsi_priv *priv = dev_get_priv(dev);

	priv->funcs.clk_enable = aic_dsi_clk_enable;
	priv->funcs.clk_disable = aic_dsi_clk_disable;
	priv->funcs.enable = aic_dsi_enable;
	priv->funcs.attach_panel = aic_dsi_attach_panel;
	priv->funcs.pixclk2mclk = aic_dsi_pixclk2mclk;
	priv->funcs.set_videomode = aic_dsi_set_videomode;
	priv->funcs.send_cmd = aic_dsi_send_cmd;
	priv->funcs.select = dsi_select;
	return 0;
}

static int aic_dsi_probe(struct udevice *dev)
{
	struct aic_dsi_priv *priv = dev_get_priv(dev);
	int ret;

	priv->dev = dev;

	priv->regs = (void *)dev_read_addr(dev);
	if (IS_ERR(priv->regs))
		return PTR_ERR(priv->regs);

	ret = clk_get_by_name(dev, "dsi", &priv->mclk);
	if (ret) {
		debug("Couldn't get dsi clock\n");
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

	ret = reset_get_by_name(dev, "dsi", &priv->reset);
	if (ret) {
		debug("Couldn't get reset line\n");
		return ret;
	}

	ret = generic_phy_get_by_name(dev, "dphy", &priv->phy);
	if (ret) {
		debug("Couldn't get the MIPI D-PHY\n");
		return ret;
	}

	g_aic_dsi_priv = priv;

	ret = aic_dsi_parse_dt(priv, dev);
	if (ret)
		return ret;

	init_module_funcs(dev);
	return 0;
}

static const struct udevice_id aic_dsi_match_ids[] = {
	{ .compatible = "artinchip,aic-mipi-dsi-v1.2" },
	{ /* sentinel*/ },
};

U_BOOT_DRIVER(disp_mipi_dsi) = {
	.name      = "disp_mipi_dsi",
	.id        = UCLASS_DISPLAY,
	.of_match  = aic_dsi_match_ids,
	.bind      = dm_scan_fdt_dev,
	.probe     = aic_dsi_probe,
	.priv_auto = sizeof(struct aic_dsi_priv),
};
