// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co., Ltd.
 * Authors:  matteo <duanmt@artinchip.com>
 */

#include <linux/kernel.h>
#include <linux/errno.h>
#include <linux/string.h>

#include "aic_dvp.h"

void aic_dvp_reg_enable(void __iomem *base,
			int offset, int bit, int enable)
{
	int tmp;

	tmp = readl(base + offset);
	tmp &= ~bit;
	if (enable)
		tmp |= bit;

	writel(tmp, base + offset);
}

void aic_dvp_enable(struct aic_dvp *dvp, int enable)
{
	aic_dvp_reg_enable(dvp->regs, DVP_CTL, DVP_CTL_EN, enable);
}

void aic_dvp_capture_start(struct aic_dvp *dvp, u32 ch)
{
	writel(DVP_OUT_CTL_CAP_ON, dvp->regs + DVP_OUT_CTL(ch));
}

void aic_dvp_capture_stop(struct aic_dvp *dvp, u32 ch)
{
	writel(0, dvp->regs + DVP_OUT_CTL(ch));
}

void aic_dvp_clr_fifo(struct aic_dvp *dvp)
{
	aic_dvp_reg_enable(dvp->regs, DVP_CTL, DVP_CTL_CLR, 1);
}

int aic_dvp_clr_int(struct aic_dvp *dvp, u32 ch)
{
	int sta = readl(dvp->regs + DVP_IRQ_STA(ch));

	writel(sta, dvp->regs + DVP_IRQ_STA(ch));
	(void)readl(dvp->regs + DVP_IRQ_STA(ch));

	return sta;
}

void aic_dvp_enable_int(struct aic_dvp *dvp, u32 ch, int enable)
{
	u32 hnum = dvp->cfg.height / 4;

	/* When HNUM IRQ happened, so we can update the address */
	if (V4L2_FIELD_IS_INTERLACED(dvp->cfg.field))
		hnum /= 2;

	if (enable)
		writel(hnum << DVP_IRQ_CFG_HNUM_SHIFT, dvp->regs + DVP_IRQ_CFG(ch));

	aic_dvp_reg_enable(dvp->regs, DVP_IRQ_EN(ch),
			   DVP_IRQ_FRAME_DONE | DVP_IRQ_HNUM, enable);
}

bool aic_dvp_is_enable(struct aic_dvp *dvp, u32 ch)
{
	return readl(dvp->regs + DVP_IRQ_EN(ch)) & DVP_IRQ_FRAME_DONE ? true : false;
}

void aic_dvp_set_pol(struct aic_dvp *dvp, u32 ch)
{
	struct v4l2_mbus_config_parallel *bus = &dvp->bus;
	u32 field_pol, vref_pol, href_pol, pclk_pol;
#ifdef CONFIG_VIDEO_ARTINCHIP_DVP_V20
	u32 reg_value = 0;
#endif

	dev_dbg(dvp->dev, "%s() flags: %#x\n", __func__, bus->flags);

	field_pol = dvp->cfg.field_active ? 0 : DVP_IN_CFG_FILED_POL_ACTIVE_LOW;
	vref_pol = bus->flags & V4L2_MBUS_VSYNC_ACTIVE_LOW ?
				DVP_IN_CFG_VSYNC_POL_FALLING : 0;

	href_pol = bus->flags & V4L2_MBUS_HSYNC_ACTIVE_HIGH ?
				DVP_IN_CFG_HREF_POL_ACTIVE_HIGH : 0;
	writel(href_pol	| vref_pol | field_pol,
	       dvp->regs + DVP_IN_CFG(ch));

	pclk_pol = bus->flags & V4L2_MBUS_PCLK_SAMPLE_RISING ?	1 : 0;

#ifdef CONFIG_VIDEO_ARTINCHIP_DVP_V20
	aic_dvp_reg_enable(dvp->regs, DVP_CTL, DVP_CTL_IN_CLK_RISING_ACTIVE, pclk_pol);

	if (dvp->is_lvds_input)
		reg_value |= DVP_CAP_CTL_LVDS_RX_SEL | DVP_CAP_PATH_NORMAL;
	else
		reg_value |= DVP_CAP_PATH_NORMAL;

	writel(reg_value, dvp->regs + DVP_CAP_CTL);
#else
	aic_dvp_reg_enable(dvp->regs, DVP_IN0_CTL, DVP_IN_CTL_CLK_POL, pclk_pol);
#endif
}

void aic_dvp_set_cfg(struct aic_dvp *dvp)
{
	struct aic_dvp_config *cfg = &dvp->cfg;
	u32 ch_sel = dvp->ch_num > 2 ? 2 : (dvp->ch_num - 1);
	u32 val;

#ifdef CONFIG_VIDEO_ARTINCHIP_DVP_V20
	val = readl(dvp->regs + DVP_CTL);
	val |= DVP_CTL_IN_FMT(cfg->input) | DVP_CTL_IN_SEQ(cfg->input_seq)
		| DVP_CTL_OUT_FMT(cfg->output)
		| DVP_CTL_CH_SEL(ch_sel);
	if (!cfg->field)
		val |= DVP_CTL_DROP_FRAME_EN;
	if (cfg->ddr_mode)
		val |= DVP_CTL_DDR_EN;

	writel(val, dvp->regs + DVP_CTL);
#else
	/* DVP_CTL: only global fields (DROP_FRAME_EN) */
	val = readl(dvp->regs + DVP_CTL);
	val |= DVP_CTL_VEDIO_CONTINUE_EN;
	if (!cfg->field)
		val |= DVP_CTL_DROP_FRAME_EN;
	writel(val, dvp->regs + DVP_CTL);
	writel(DVP_QOS_QOS2(0xC) | DVP_QOS_QOS1(0xA) | DVP_QOS_QOS0(0x6)
	       | DVP_QOS_LVL1(256) | DVP_QOS_LVL0(48),
	       dvp->regs + DVP_QOS_CFG);

	/* DVP_IN0_CTL: per-input-port config */
	val = readl(dvp->regs + DVP_IN_CTL(0));
	val |= DVP_IN_CTL_IN_FMT(cfg->input)
		| DVP_IN_CTL_IN_SEQ(cfg->input_seq)
		| DVP_IN_CTL_OUT_FMT(cfg->output)
		| DVP_IN_CTL_CH_SEL(ch_sel)
		| DVP_IN_CTL_EN;
	if (cfg->ddr_mode)
		val |= DVP_IN_CTL_DDR_EN;

	writel(val, dvp->regs + DVP_IN_CTL(0));

	if (dvp->ch_num > 1)
		writel(DVP_CH_DEFAULT_REF_ID, dvp->regs + DVP_IN_CH_REF_ID(0));
#endif
}

void aic_dvp_set_size(struct aic_dvp *dvp, u32 ch)
{
	struct aic_dvp_config *cfg = &dvp->cfg;
	u32 height, stride0, stride1, val;

	if (cfg->stride[0] == 0) {
		dev_err(dvp->dev, "Ch%d: stride[0] is 0!\n", ch);
		WARN_ON(1);
		return;
	}

	if (cfg->output != DVP_OUT_RAW_PASSTHROUGH && dvp->fmt.num_planes > 1) {
		if (cfg->stride[1] == 0) {
			dev_err(dvp->dev, "Ch%d: stride[1] is 0 for multi-plane format!\n", ch);
			WARN_ON(1);
			return;
		}
	}

	if (cfg->field) {
		height  = cfg->height / 2;
		stride0 = cfg->stride[0] * 2;
		stride1 = cfg->stride[1] * 2;
	} else {
		height  = cfg->height;
		stride0 = cfg->stride[0];
		stride1 = cfg->stride[1];
	}

	if (cfg->output == DVP_OUT_RAW_PASSTHROUGH || cfg->input == DVP_IN_BT1120_16)
		val = DVP_OUT_HOR_NUM(cfg->width, cfg->stride[0] / cfg->width, 0);
	else if (cfg->input == DVP_IN_RGB888)
		val = DVP_OUT_HOR_NUM_RGB24(cfg->width, 0);
	else
		val = DVP_OUT_HOR_NUM_YUV(cfg->width, 0);

	writel(val, dvp->regs + DVP_OUT_HOR_SIZE(ch));

	writel(DVP_OUT_VER_NUM(height, 0), dvp->regs + DVP_OUT_VER_SIZE(ch));

	writel(stride0, dvp->regs + DVP_OUT_LINE_STRIDE0(ch));
	writel(stride1, dvp->regs + DVP_OUT_LINE_STRIDE1(ch));
}

void aic_dvp_update_buf_addr(struct aic_dvp *dvp, u32 ch,
			     struct aic_dvp_buf *buf, u32 offset)
{
	if (buf->paddr[0] == 0) {
		dev_err(dvp->dev, "Ch%d: plane 0 address is 0!\n", ch);
		WARN_ON(1);
		return;
	}

	writel(buf->paddr[0] + offset, dvp->regs + DVP_OUT_ADDR_BUF(ch, 0));

	if (dvp->fmt.num_planes > 1) {
		if (buf->paddr[1] == 0) {
			dev_err(dvp->dev, "Ch%d: plane 1 address is 0 but num_planes=%d!\n",
				ch, dvp->fmt.num_planes);
			WARN_ON(1);
			return;
		}
		writel(buf->paddr[1] + offset, dvp->regs + DVP_OUT_ADDR_BUF(ch, 1));
	}
}

void aic_dvp_update_ctl(struct aic_dvp *dvp, u32 ch)
{
	writel(1, dvp->regs + DVP_OUT_UPDATE_CTL(ch));
}

void hal_dvp_record_mode(struct aic_dvp *dvp, u32 ch)
{
	writel(DVP_OUT_VIDEO_CTL | (dvp->frame_offset & DVP_OUT_FRA_NUM_MASK),
	       dvp->regs + DVP_OUT_FRA_NUM(ch));
}

static bool g_top_field[DVP_MAX_CH_NUM];

u32 aic_dvp_get_current_xy(struct aic_dvp *dvp, u32 ch)
{
	u32 val = readl(dvp->regs + DVP_IN_HOR_SIZE(ch));

	g_top_field[ch] = val & DVP_IN_HOR_SIZE_XY_CODE_F ? false : true;
	dev_dbg(dvp->dev, "XY: %#x, is %s\n",
		(u32)(val & DVP_IN_HOR_SIZE_XY_CODE_MASK),
		g_top_field[ch] ? "Top" : "Bottom");

	return g_top_field[ch];
}

u32 aic_dvp_is_top_field(u32 ch)
{
	return g_top_field[ch];
}

u32 aic_dvp_is_bottom_field(u32 ch)
{
	return !g_top_field[ch];
}

void aic_dvp_field_tag_clr(u32 ch)
{
	g_top_field[ch] = false;
}
