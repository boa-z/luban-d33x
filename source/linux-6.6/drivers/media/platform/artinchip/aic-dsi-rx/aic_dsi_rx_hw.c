// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2020-2025 ArtInChip Technology Co., Ltd.
 * Authors:  matteo <duanmt@artinchip.com>
 */

#include <linux/kernel.h>
#include <linux/errno.h>
#include <linux/string.h>
#include <linux/delay.h>

#include "aic_dsi_rx.h"

struct aic_dsi_irq_bit g_dsi_rx_triggers_irq_bits[] = {
	{DSI_IRQ_RX_TRIGGERS(0), "Rx trigger0"},
	{DSI_IRQ_RX_TRIGGERS(1), "Rx trigger1"},
	{DSI_IRQ_RX_TRIGGERS(2), "Rx trigger2"},
	{DSI_IRQ_RX_TRIGGERS(3), "Rx trigger3"},
	{0, NULL}
};

struct aic_dsi_irq_bit g_dsi_err_rpt_irq_bits[] = {
	{DSI_IRQ_ERR_RPT_RX_INVALID_CODE_HS, "Rx invalid code HS"},
	{DSI_IRQ_ERR_RPT_PROTOCOL,           "Protocol"},
	{DSI_IRQ_ERR_RPT_WC_MISMATCH,        "WC mismatch"},
	{DSI_IRQ_ERR_RPT_INVALID_VC,         "Invalid VC"},
	{DSI_IRQ_ERR_RPT_INVALID_DT,         "Invalid DT"},
	{DSI_IRQ_ERR_RPT_CRC,                "CRC"},
	{DSI_IRQ_ERR_RPT_ECC_MULTI_BIT,      "ECC multi-bit"},
	{DSI_IRQ_ERR_RPT_ECC_1BIT,           "ECC 1 bit"},
	{DSI_IRQ_ERR_RPT_CONTENTION,         "Contention"},
	{DSI_IRQ_ERR_RPT_CTRL,               "Control"},
	{DSI_IRQ_ERR_RPT_PERIPHERAL_TO,      "Peripheral timeout"},
	{DSI_IRQ_ERR_RPT_SYNC_ESC,           "Sync escape"},
	{DSI_IRQ_ERR_RPT_ESC,                "Escape"},
	{DSI_IRQ_ERR_RPT_EOT,                "EOT"},
	{DSI_IRQ_ERR_RPT_SOT_SYNC,           "SOT sync"},
	{DSI_IRQ_ERR_RPT_SOT,                "SOT"},
	{0, NULL}
};

struct aic_dsi_irq_bit g_dsi_vdi_irq_bits[] = {
	{DSI_IRQ_VDI_HLINE_ERR,  "Hline error"},
	{DSI_IRQ_VDI_INVALID_VC, "Invalid VC"},
	{0, NULL}
};

struct aic_dsi_irq_bit g_dsi_cdi_irq_bits[] = {
	{DSI_IRQ_CDI_RESP_DELAY,      "Response delay"},
	{DSI_IRQ_CDI_RESP_INVALID_VC, "Response Invalid VC"},
	{DSI_IRQ_CDI_RESP_MISMATCH,   "Response mismatch"},
	{DSI_IRQ_CDI_INVALID_VC,      "Invalid VC"},
	{DSI_IRQ_CDI_RDY_TO,          "Ready timeout"},
	{0, NULL}
};

struct aic_dsi_irq_bit g_dsi_dev_irq_bits[] = {
	{DSI_IRQ_DSI_DEV_EOTP_ERR,    "EOTP error"},
	{DSI_IRQ_DSI_DEV_VC0_HDR_ERR, "VC0 header error"},
	{DSI_IRQ_DSI_DEV_VC1_HDR_ERR, "VC1 header error"},
	{DSI_IRQ_DSI_DEV_VC2_HDR_ERR, "VC2 header error"},
	{DSI_IRQ_DSI_DEV_VC3_HDR_ERR, "VC3 header error"},
	{0, NULL}
};

struct aic_dsi_irq_bit g_dsi_phy_irq_bits[] = {
	{DSI_IRQ_PHY_HSRX_TO,       "HS RX timeout"},
	{DSI_IRQ_PHY_LPTX_RDY_TO,   "LP TX ready timeout"},
	{DSI_IRQ_PHY_L3_ERR_SOT_HS, "L3 RX error SOT HS"},
	{DSI_IRQ_PHY_L2_ERR_SOT_HS, "L2 RX error SOT HS"},
	{DSI_IRQ_PHY_L1_ERR_SOT_HS, "L1 RX error SOT HS"},
	{DSI_IRQ_PHY_L0_ERR_SOT_HS, "L0 RX error SOT HS"},
	{0, NULL}
};

struct aic_dsi_irq_bit g_dsi_fifo_fatal_irq_bits[] = {
	{DSI_IRQ_FIFO_FATAL_VDI_PIX_UF,  "VDI pixel underflow"},
	{DSI_IRQ_FIFO_FATAL_VDI_PIX_OF,  "VDI pixel overflow"},
	{DSI_IRQ_FIFO_FATAL_VDI_CTRL_OF, "VDI control overflow"},
	{DSI_IRQ_FIFO_FATAL_CDI_PLD_OF,  "VDI payload overflow"},
	{DSI_IRQ_FIFO_FATAL_CDI_HDR_OF,  "VDI header overflow"},
	{DSI_IRQ_FIFO_FATAL_LPTX_OF,     "LP TX overflow"},
	{DSI_IRQ_FIFO_FATAL_LPRX_OF,     "LP RX overflow"},
	{0, NULL}
};

struct aic_dsi_irq_bit g_dsi_vdi_fatal_irq_bits[] = {
	{DSI_IRQ_VDI_FATAL_PIXEL_MISMATCH, "Pixel mismatch"},
	{DSI_IRQ_VDI_FATAL_TIMING_ERR,     "Timing error"},
	{0, NULL}
};

struct aic_dsi_irq_bit g_dsi_cdi_fatal_irq_bits[] = {
	{DSI_IRQ_CDI_FATAL_RESP_INVALID_DT, "Response Invalid DT"},
	{DSI_IRQ_CDI_FATAL_RESP_TO,         "Response timeout"},
	{0, NULL}
};

struct aic_dsi_irq_bit g_dsi_dev_fatal_irq_bits[] = {
	{DSI_IRQ_DSI_DEV_FATAL_INVALID_DT,       "Invalid DT"},
	{DSI_IRQ_DSI_DEV_FATAL_CMD_SEQ_ERR,      "Command sequence error"},
	{DSI_IRQ_DSI_DEV_FATAL_HDR_ERR,          "Header error"},
	{DSI_IRQ_DSI_DEV_FATAL_VC3_PLD_MISM_ERR, "VC3 payload mismatch"},
	{DSI_IRQ_DSI_DEV_FATAL_VC2_PLD_MISM_ERR, "VC2 payload mismatch"},
	{DSI_IRQ_DSI_DEV_FATAL_VC1_PLD_MISM_ERR, "VC1 payload mismatch"},
	{DSI_IRQ_DSI_DEV_FATAL_VC0_PLD_MISM_ERR, "VC0 payload mismatch"},
	{DSI_IRQ_DSI_DEV_FATAL_VC3_PLD_ERR,      "VC3 payload error"},
	{DSI_IRQ_DSI_DEV_FATAL_VC2_PLD_ERR,      "VC2 payload error"},
	{DSI_IRQ_DSI_DEV_FATAL_VC1_PLD_ERR,      "VC1 payload error"},
	{DSI_IRQ_DSI_DEV_FATAL_VC0_PLD_ERR,      "VC0 payload error"},
	{0, NULL}
};

struct aic_dsi_irq_bit g_dsi_phy_fatal_irq_bits[] = {
	{DSI_IRQ_PHY_FATAL_L3_ERR_CONTROL,     "L3 control error"},
	{DSI_IRQ_PHY_FATAL_L3_ERR_ESC,         "L3 escape error"},
	{DSI_IRQ_PHY_FATAL_L3_ERR_SOT_SYNC_HS, "L3 SOT sync HS error"},
	{DSI_IRQ_PHY_FATAL_L2_ERR_CONTROL,     "L2 control error"},
	{DSI_IRQ_PHY_FATAL_L2_ERR_ESC,         "L2 escape error"},
	{DSI_IRQ_PHY_FATAL_L2_ERR_SOT_SYNC_HS, "L2 SOT sync HS error"},
	{DSI_IRQ_PHY_FATAL_SKEW,               "Skew"},
	{DSI_IRQ_PHY_FATAL_L1_ERR_CONTROL,     "L1 control error"},
	{DSI_IRQ_PHY_FATAL_L1_ERR_ESC,         "L1 escape error"},
	{DSI_IRQ_PHY_FATAL_L1_ERR_SOT_SYNC_HS, "L1 SOT sync HS error"},
	{DSI_IRQ_PHY_FATAL_LPTX_TO,            "LP TX timeout"},
	{DSI_IRQ_PHY_FATAL_L0_ERR_CD_LP1,      "L0 CD LP1 error"},
	{DSI_IRQ_PHY_FATAL_L0_ERR_CD_LP0,      "L0 CD LP0 error"},
	{DSI_IRQ_PHY_FATAL_L0_ERR_SYNC_ESC,    "L0 SOT sync escape error"},
	{DSI_IRQ_PHY_FATAL_L0_ERR_CONTROL,     "L0 control error"},
	{DSI_IRQ_PHY_FATAL_L0_ERR_ESC,         "L0 escape error"},
	{DSI_IRQ_PHY_FATAL_L0_ERR_SOT_SYNC_HS, "L0 SOT sync HS error"},
	{0, NULL}
};

static void dsi_setbit(struct aic_dsi *dsi, int offset, int bit, bool enable)
{
	if (enable)
		writel_bit(bit, dsi->regs + offset);
	else
		writel_clrbit(bit, dsi->regs + offset);
}

static void dsi_setbits(struct aic_dsi *dsi, int offset, int mask, int shift, u32 val)
{
	writel_bits(val, mask, shift, dsi->regs + offset);
}

void aic_dsi_cdi_reset(struct aic_dsi *dsi)
{
}

void aic_dsi_dphy_reset(struct aic_dsi *dsi)
{
	dsi_setbit(dsi, DSI_DEV_CTL, DSI_DEV_CTL_PHY_RST, true);
	usleep_range(50, 60);
}

void aic_dsi_dphy_poweron(struct aic_dsi *dsi)
{
	dsi_setbit(dsi, DSI_DEV_CTL, DSI_DEV_CTL_PHY_POWERON, true);
	usleep_range(50, 60);
}

void aic_dsi_reset(struct aic_dsi *dsi)
{
	/* Pulse soft_rstn low->high (assert then release the digital reset). */
	dsi_setbit(dsi, DSI_DEV_CTL, DSI_DEV_CTL_SOFT_RST, false);
	usleep_range(50, 60);
	dsi_setbit(dsi, DSI_DEV_CTL, DSI_DEV_CTL_SOFT_RST, true);
	usleep_range(50, 60);
}

void aic_dsi_set_blank(struct aic_dsi *dsi, u32 reg, u32 mask, u32 val)
{
	writel(val & mask, dsi->regs + reg);
}

void aic_dsi_enable(struct aic_dsi *dsi, bool enable)
{
	dsi_setbits(dsi, DSI_DEV_CTL,
		    DSI_DEV_CTL_LANES_NUM_MASK, DSI_DEV_CTL_LANES_NUM_SHIFT,
		    dsi->cfg.data_lanes - 1);

	dsi_setbit(dsi, DSI_DEV_CTL, DSI_DEV_CTL_HSRX_EOTP_EN, dsi->cfg.hs_eotp);

	/*
	 * TODO: LPTX_EOTP_EN (bit25) and LPRX_EOTP_EN (bit24) are intentionally left
	 * at reset default (0): they govern EoTP on the LP command (CDI)
	 * transmit/receive paths, which this pure-video capture driver never
	 * exercises (DSI_USE_CDI is disabled; the device does not transmit DSI).
	 * Revisit only if command-mode/CDI support is added.
	 */
}

void aic_dsi_capture_start(struct aic_dsi *dsi)
{
	writel(0, dsi->regs + DSI_WB_CAP_CTL);
}

void aic_dsi_capture_stop(struct aic_dsi *dsi)
{
	writel(0, dsi->regs + DSI_WB_CAP_CTL);
}

void aic_dsi_clr_fifo(struct aic_dsi *dsi)
{

}

int aic_dsi_clr_irq_main(struct aic_dsi *dsi)
{
	return readl(dsi->regs + DSI_IRQ_ST_MAIN); // Read and clear
}

bool aic_dsi_wb_has_irq(struct aic_dsi *dsi)
{
	return readl(dsi->regs + DSI_WB_IRQ_SOURCE) == 1;
}

int aic_dsi_clr_irq_wb(struct aic_dsi *dsi)
{
	int sta = readl(dsi->regs + DSI_WB_IRQ_ST);

	writel(sta, dsi->regs + DSI_WB_IRQ_ST);
	return sta;
}

void aic_dsi_wb_enable(struct aic_dsi *dsi, bool enable)
{
	dsi_setbit(dsi, DSI_WB_CTL, DSI_WB_CTL_AXI_RESP_EN | DSI_WB_CTL_EN, enable);
}

void aic_dsi_wb_qos_set(struct aic_dsi *dsi)
{
	writel(DSI_WB_QOS_CTL |
	       (96 << DSI_WB_QOS_LV1_SHIFT) |
	       (48 << DSI_WB_QOS_LV0_SHIFT) |
	       (0xC << DSI_WB_QOS_CFG_H_SHIFT) |
	       (0xA << DSI_WB_QOS_CFG_M_SHIFT) | 0x6,
	       dsi->regs + DSI_WB_AXI_QOS_CFG);
}

void aic_dsi_enable_irq(struct aic_dsi *dsi, bool enable)
{
	s32 i, j, val = 0;
	struct {
		u32 offset;
		struct aic_dsi_irq_bit *irq_bits;
	} irq_entry[] = {
		{DSI_IRQ_EN_RX_TRIGGERS,   g_dsi_rx_triggers_irq_bits},
#ifdef DSI_USE_ERR_RPT_IRQ
		{DSI_IRQ_EN_ERR_RPT,       g_dsi_err_rpt_irq_bits},
#endif
		{DSI_IRQ_EN_VDI,           g_dsi_vdi_irq_bits},
		{DSI_IRQ_EN_CDI,           g_dsi_cdi_irq_bits},
#ifdef DSI_USE_DSI_DEV_IRQ
		{DSI_IRQ_EN_DSI_DEV,       g_dsi_dev_irq_bits},
#endif
		{DSI_IRQ_EN_PHY,           g_dsi_phy_irq_bits},
		{DSI_IRQ_EN_FIFO_FATAL,    g_dsi_fifo_fatal_irq_bits},
		{DSI_IRQ_EN_VDI_FATAL,     g_dsi_vdi_fatal_irq_bits},
		{DSI_IRQ_EN_CDI_FATAL,     g_dsi_cdi_fatal_irq_bits},
#ifdef DSI_USE_DSI_DEV_FATAL_IRQ
		{DSI_IRQ_EN_DSI_DEV_FATAL, g_dsi_dev_fatal_irq_bits},
#endif
		{DSI_IRQ_EN_PHY_FATAL,     g_dsi_phy_fatal_irq_bits},
	};

	if (enable)
		writel(dsi->cfg.height / 4, dsi->regs + DSI_WB_LINE_NUM);

	for (i = 0; i < ARRAY_SIZE(irq_entry); i++) {
		struct aic_dsi_irq_bit *irq_bits = irq_entry[i].irq_bits;

		val = 0;
		for (j = 0; ; j++) {
			if (irq_bits[j].mask == 0)
				break;

			val |= irq_bits[j].mask;
		}
		writel(enable ? val : 0, dsi->regs + irq_entry[i].offset);
	}

	writel(DSI_WB_IRQ_CARED, dsi->regs + DSI_WB_IRQ_EN);
}

void aic_dsi_set_pol(struct aic_dsi *dsi)
{
}

void aic_dsi_cdi_enable(struct aic_dsi *dsi, bool enable)
{
	dsi_setbit(dsi, DSI_CDI_LP_IRQ_EN, DSI_CDI_LP_IRQ_CARED, enable);
}

int aic_dsi_clr_irq_cdi(struct aic_dsi *dsi)
{
	int val = readl(dsi->regs + DSI_CDI_LP_IRQ_ST);

	writel(val, dsi->regs + DSI_CDI_LP_IRQ_ST);
	return val;
}

int aic_dsi_cdi_rx_data(struct aic_dsi *dsi)
{
	return readl(dsi->regs + DSI_CDI_LPRX_DATA);
}

void aic_dsi_cdi_tx_data(struct aic_dsi *dsi, int val)
{
	writel(val, dsi->regs + DSI_CDI_LPTX_DATA);
}

void aic_dsi_set_cfg(struct aic_dsi *dsi)
{
	struct aic_dsi_config *cfg = &dsi->cfg;

	if (cfg->cdi_enable) {
		dsi_setbits(dsi, DSI_CDI_CFG, DSI_CDI_CFG_DCS_DATA_TYPE_MASK,
			    DSI_CDI_CFG_DCS_DATA_TYPE_SHIFT, cfg->input_fmt);
		dsi_setbit(dsi, DSI_CDI_CFG, DSI_CDI_CFG_VALID_VC1, true);
		writel(0xa, dsi->regs + DSI_CDI_CLK_CFG);
	}
	/*
	 * VDI (video data input): select the packet mode and the VC carrying
	 * the video stream, both from DT (cfg->event_mode / cfg->video_vc).
	 * Defaults are event/burst on VC0, matching the known-good bring-up
	 * reference and most video sources; left at the reset default (pulse
	 * mode) the VDI never hands pixels to the writeback and no frame is
	 * captured.
	 */
	dsi_setbits(dsi, DSI_VDI_CFG, DSI_VDI_CFG_VALID_VC_MASK,
		    DSI_VDI_CFG_VALID_VC_SHIFT, cfg->video_vc);
	dsi_setbit(dsi, DSI_VDI_CFG, DSI_VDI_CFG_EVENT_MODE, cfg->event_mode);

	writel(cfg->width + cfg->hmargin, dsi->regs + DSI_WB_IMG_HSIZE);
	writel(cfg->height + cfg->vmargin, dsi->regs + DSI_WB_IMG_VSIZE);

	WARN_ON((cfg->stride[0] == 0) || (cfg->stride[1] == 0));
	pr_debug("[DSI Rx] In format %d, stride: %d - %d\n",
		 cfg->input_fmt, cfg->stride[0], cfg->stride[1]);
	writel(cfg->stride[0], dsi->regs + DSI_WB_STRIDE_Y);
	if (cfg->stride[1] > 16)
		writel(cfg->stride[1], dsi->regs + DSI_WB_STRIDE_C);

	if (cfg->output_fmt == DSI_OUT_NV21_NV61)
		dsi_setbit(dsi, DSI_WB_CTL, DSI_WB_CTL_VU_MODE, true);
	else
		dsi_setbit(dsi, DSI_WB_CTL, DSI_WB_CTL_VU_MODE, false);

	writel(DSI_WB_HV_SIZE(dsi->cfg.width, 1), dsi->regs + DSI_WB_HOR_SIZE);
	writel(DSI_WB_HV_SIZE(dsi->cfg.height, 1), dsi->regs + DSI_WB_VER_SIZE);
	writel(DSI_WB_FRA_NUM_VIDEO_CTL | 0x3, dsi->regs + DSI_WB_FRA_NUM);
}

void aic_dsi_update_buf_addr(struct aic_dsi *dsi, struct aic_dsi_buf *buf)
{
	WARN_ON((buf->paddr[0] == 0) || (buf->paddr[1] == 0));
	writel(buf->paddr[0], dsi->regs + DSI_WB_BASE_Y_L);
	writel(buf->paddr[1], dsi->regs + DSI_WB_BASE_C_L);
}

void aic_dsi_update_ctl(struct aic_dsi *dsi)
{
	writel(1, dsi->regs + DSI_WB_UPDATE);
}
