// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2020-2025 ArtInChip Technology Co., Ltd.
 * Authors:  matteo <duanmt@artinchip.com>
 */

#include <linux/kernel.h>
#include <linux/errno.h>
#include <linux/string.h>

#include "aic_csi.h"

static void csi_setbit(struct aic_csi *csi, int offset, int bit, int enable)
{
	int tmp;

	tmp = readl(csi->regs + offset);
	tmp &= ~bit;
	if (enable)
		tmp |= bit;

	writel(tmp, csi->regs + offset);
}

void aic_csi_ipi_reset(struct aic_csi *csi)
{
	writel(1, csi->regs + CSI_SOFTRSTN);
}

void aic_csi_dphy_reset(struct aic_csi *csi)
{
	csi_setbit(csi, CSI_CTL, CSI_CTL_PHY_RSTZ, 1);
}

void aic_csi_dphy_poweron(struct aic_csi *csi)
{
	csi_setbit(csi, CSI_CTL, CSI_CTL_PHY_SHUTDOWNZ, 1);
}

void aic_csi_reset(struct aic_csi *csi)
{
	csi_setbit(csi, CSI_CTL, CSI_CTL_CSI_RESET, 1);
}

void aic_csi_set_blank(struct aic_csi *csi, u32 reg, u32 mask, u32 val)
{
	writel(val & mask, csi->regs + reg);
}

void aic_csi_enable(struct aic_csi *csi, bool enable)
{
	u32 val = readl(csi->regs + CSI_CTL);

	val &= ~CSI_CTL_LANES_MASK;
	val |= (csi->cfg.data_lanes - 1) << CSI_CTL_LANES_SHIFT;
	writel(val, csi->regs + CSI_CTL);

	writel(0x2c, csi->regs + CSI_MEM_FLUSH);
	writel(0x86030CA6, csi->regs + 0xF00);
}

void aic_csi_capture_start(struct aic_csi *csi, u32 ch)
{
	writel(CSI_WB_CAP_CTL_ON, csi->regs + CSI_WB_CAP_CTL);
}

void aic_csi_capture_stop(struct aic_csi *csi, u32 ch)
{
	writel(0, csi->regs + CSI_WB_CAP_CTL);
}

void aic_csi_clr_fifo(struct aic_csi *csi)
{
	csi_setbit(csi, CSI_MEM_FLUSH, CSI_MEM_FLUSH_FLUSH, 1);
}

int aic_csi_clr_int_main(struct aic_csi *csi)
{
	int sta = readl(csi->regs + CSI_IRQ_ST_MAIN);

	writel(sta, csi->regs + CSI_IRQ_ST_MAIN);
	return sta;
}

int aic_csi_clr_int_phy_err(struct aic_csi *csi)
{
	int sta = readl(csi->regs + CSI_IRQ_ST_PHY_ERR);

	writel(sta, csi->regs + CSI_IRQ_ST_PHY_ERR);
	return sta;
}

int aic_csi_clr_int_wb(struct aic_csi *csi, u32 ch)
{
	int sta = readl(csi->regs + CSI_WB_INT_ST(ch));

	writel(sta, csi->regs + CSI_WB_INT_ST(ch));
	return sta;
}

void aic_csi_wb_enable(struct aic_csi *csi, bool enable)
{
	csi_setbit(csi, CSI_WB_CTL, CSI_WB_CTL_EN, enable);
}

void aic_csi_dphy_enable_int(struct aic_csi *csi, bool enable)
{
	csi_setbit(csi, CSI_IRQ_EN_PHY_ERR,
		   CSI_IRQ_EN_PHY_ERR_LANE_START_EN(0), enable);
}

void aic_csi_enable_int(struct aic_csi *csi, u32 ch, bool enable)
{
	if (enable)
		writel(csi->cfg.height / 4, csi->regs + CSI_WB_LINE_NUM(ch));

	csi_setbit(csi, CSI_IRQ_EN_PHY_ERR,
		   CSI_IRQ_EN_PHY_ERR_LANE_START_EN(0) |
		   CSI_IRQ_EN_PHY_ERR_VC_CRC_EN(0), enable);
	csi_setbit(csi, CSI_WB_INT_EN(ch), CSI_WB_INT_CARED(ch), enable);
}

void aic_csi_set_pol(struct aic_csi *csi, u32 ch)
{
}

void aic_csi_ipi_enable(struct aic_csi *csi, bool enable)
{
	csi_setbit(csi, CSI_MODE, CSI_MODE_EN, enable);
}

void aic_csi_set_cfg(struct aic_csi *csi, u32 ch)
{
	struct aic_csi_config *cfg = &csi->cfg;
	u32 val;

	/* CSI_MODE: merged IPI_MODE + IPI_VCID + IPI_DT */
	val = (cfg->input_fmt << CSI_MODE_DT_SHIFT) & CSI_MODE_DT_MASK;
	val |= CSI_MODE_CUT_THROUGH;
	writel(val, csi->regs + CSI_MODE);
	writel(CSI_ADV_FEATURES_FS_CHECK_MODE, csi->regs + CSI_ADV_FEATURES);

	writel(cfg->width + cfg->hmargin, csi->regs + CSI_WB_IMG_HSIZE(ch));
	writel(cfg->height + cfg->vmargin, csi->regs + CSI_WB_IMG_VSIZE(ch));

	WARN_ON((cfg->stride[0] == 0) || (cfg->stride[1] == 0));
	writel(cfg->stride[0], csi->regs + CSI_WB_STRIDE_Y(ch));
	if (cfg->stride[1] > 16)
		writel(cfg->stride[1], csi->regs + CSI_WB_STRIDE_C(ch));

	if (cfg->output_fmt == CSI_OUT_NV12_NV16)
		csi_setbit(csi, CSI_WB_CTL, CSI_WB_CTL_VU_MODE, 0);
	else
		csi_setbit(csi, CSI_WB_CTL, CSI_WB_CTL_VU_MODE, 1);

	writel(CSI_WB_HV_SIZE(csi->cfg.width, max(1, cfg->hmargin / 2)),
	       csi->regs + CSI_WB_HOR_SIZE(ch));
	writel(CSI_WB_HV_SIZE(csi->cfg.height, max(1, cfg->vmargin / 2)),
	       csi->regs + CSI_WB_VER_SIZE(ch));
	writel(CSI_WB_FRA_NUM_WB_VIDEO_CTL | 0x3, csi->regs + CSI_WB_FRA_NUM(ch));

	writel((0x200 << CSI_HSYNC_HLINE_SHIFT) | 1,
	       csi->regs + CSI_HSYNC_TIME);
	writel((0xa << CSI_HPORCH_HBP_SHIFT) | 0,
	       csi->regs + CSI_HPORCH_TIME);
	writel((csi->cfg.height << CSI_VSYNC_VACTIVE_SHIFT) | 2,
	       csi->regs + CSI_VSYNC_LINES);
	writel((2 << CSI_VPORCH_VBP_SHIFT) | 2,
	       csi->regs + CSI_VPORCH_LINES);
}

void aic_csi_update_buf_addr(struct aic_csi *csi, u32 ch, struct aic_csi_buf *buf)
{
	WARN_ON((buf->paddr[0] == 0) || (buf->paddr[1] == 0));
	writel(buf->paddr[0], csi->regs + CSI_WB_BASE_Y_L(ch));
	writel(buf->paddr[1], csi->regs + CSI_WB_BASE_C_L(ch));
}

void aic_csi_update_ctl(struct aic_csi *csi, u32 ch)
{
	writel(1, csi->regs + CSI_WB_UPDATE(ch));
}
