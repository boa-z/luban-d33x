// SPDX-License-Identifier: GPL-2.0-only
/*
 * Hardware operations for ArtInChip LVDS Rx V1.0 controller.
 *
 * Copyright (C) 2023-2026 ArtInChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#include <linux/kernel.h>
#include <linux/errno.h>
#include <linux/string.h>

#include "aic_lvds_rx.h"

static void lvds_rx_reg_enable(void __iomem *base, int offset,
			       u32 bit, int enable)
{
	u32 tmp = readl(base + offset);

	tmp &= ~bit;
	if (enable)
		tmp |= bit;
	writel(tmp, base + offset);
}

/* ===========================================================================
 * WB controller operations (modeled after DVP 2.0/2.1 hw.c)
 *
 * One register block per LVDS link: buffer address, capture control,
 * interrupts and the OUT_*_SIZE registers are per block.  The format registers
 * of an image spanning several links go into every block of the image -- see
 * lvds_rx_image_blocks().
 *
 * Locking: this file only touches registers and never takes a lock.  The
 * caller holds one: lvds->hw_lock for the controller-global registers
 * (LVDS_RX_CTL, FIFO clear), link->qlock for the per-channel and per-image
 * ones.  Order: qlock -> hw_lock; the ISR takes them in that order and no path
 * takes them in the opposite one.  The stop wait sleeps and must not be called
 * under either lock.
 * =========================================================================== */

void aic_lvds_rx_enable(struct aic_lvds_rx *lvds, int enable)
{
	lvds_rx_reg_enable(lvds->regs, LVDS_RX_CTL, LVDS_RX_CTL_EN, enable);
}

/*
 * Enable or disable the LVDS input path of an image.
 *
 * The caller holds lvds->hw_lock.  Every block that carries the image gets
 * its LVDSn_RX_EN bit: one block for a normal image, both blocks in dual-link
 * mode.
 */
void aic_lvds_rx_input_enable(struct aic_lvds_rx *lvds, u32 ch, int enable)
{
	u32 blocks = lvds_rx_image_blocks(lvds, ch);
	u32 bits = 0;

	if (blocks & BIT(0))
		bits |= LVDS_RX_CTL_LVDS0_RX_EN;
	if (blocks & BIT(1))
		bits |= LVDS_RX_CTL_LVDS1_RX_EN;

	lvds_rx_reg_enable(lvds->regs, LVDS_RX_CTL, bits, enable);
}

/* The caller holds link->qlock */
void aic_lvds_rx_capture_start(struct aic_lvds_rx *lvds, u32 ch)
{
	writel(LVDS_RX_OUT_CTL_CAP_ON, lvds->regs + LVDS_RX_OUT_CTL(ch));
}

/* The caller holds link->qlock */
void aic_lvds_rx_capture_stop(struct aic_lvds_rx *lvds, u32 ch)
{
	writel(0, lvds->regs + LVDS_RX_OUT_CTL(ch));
}

void aic_lvds_rx_clr_fifo(struct aic_lvds_rx *lvds)
{
	lvds_rx_reg_enable(lvds->regs, LVDS_RX_CTL, LVDS_RX_CTL_CLR, 1);
}

int aic_lvds_rx_clr_int(struct aic_lvds_rx *lvds, u32 ch)
{
	int sta = readl(lvds->regs + LVDS_RX_IRQ_STA(ch));

	writel(sta, lvds->regs + LVDS_RX_IRQ_STA(ch));
	(void)readl(lvds->regs + LVDS_RX_IRQ_STA(ch));

	return sta;
}

void aic_lvds_rx_enable_int(struct aic_lvds_rx *lvds, u32 ch, int enable)
{
	if (enable) {
		/* Set HNUM threshold at 1/4 of frame height so we can
		 * pre-load the next buffer address early in the frame.
		 */
		u32 hnum = lvds->link[ch].fmt.height / 4;

		writel(hnum << LVDS_RX_IRQ_CFG_HNUM_SHIFT,
		       lvds->regs + LVDS_RX_IRQ_CFG(ch));
	}

	/* Enable both frame-done and HNUM interrupts */
	lvds_rx_reg_enable(lvds->regs, LVDS_RX_IRQ_EN(ch),
			   LVDS_RX_IRQ_FRA_DONE | LVDS_RX_IRQ_HNUM, enable);
}

void aic_lvds_rx_set_pol(struct aic_lvds_rx *lvds, u32 ch)
{
	u32 val, blocks, i;

	/* Default polarities: VSYNC active-low, HREF active-high,
	 * PCLK rising edge.
	 */
	val = LVDS_RX_IN_CFG_VSYNC_POL_FALLING |
	      LVDS_RX_IN_CFG_HREF_POL_ACTIVE_HIGH;

	blocks = lvds_rx_image_blocks(lvds, ch);
	for (i = 0; i < LVDS_RX_MAX_CH; i++)
		if (blocks & BIT(i))
			writel(val, lvds->regs + LVDS_RX_IN_CFG(i));
}

void aic_lvds_rx_set_cfg(struct aic_lvds_rx *lvds)
{
	u32 val, blocks, ch;

	val = readl(lvds->regs + LVDS_RX_CTL);

	/* The RX input path of a link is enabled by
	 * aic_lvds_rx_input_enable(), not here: a stream must only enable the
	 * blocks that carry its image.
	 */

	/* Some boards connect the two links in the opposite order.  Set the
	 * dual-link order from link-swap; without it the swap bit is clear.
	 */
	val &= ~(LVDS_RX_CTL_DUAL_LINK_EN | LVDS_RX_CTL_DUAL_LINK_SWAP);
	if (lvds->link_mode == LVDS_RX_DUAL_LINK) {
		val |= LVDS_RX_CTL_DUAL_LINK_EN;
		if (lvds_rx_is_half_swapped(lvds))
			val |= LVDS_RX_CTL_DUAL_LINK_SWAP;
	}

	/* CH0_INDEX and CH1_INDEX keep their reset values of 0 and 1. */

	/* Enable AXI response checking */
	val |= LVDS_RX_CTL_AXI_RESP_EN;

	/* Enable capture interrupt on FIFO-full */
	val |= LVDS_RX_CTL_CAP_IFULL_EN;

	/* Video continue mode: keep capturing frame after frame */
	val |= LVDS_RX_CTL_VIDEO_CONTINUE_EN;

	/* False frame detection */
	val |= LVDS_RX_CTL_FALSE_FRAME_EN;

	/* CHn_RGB_ORDER is R/W and keeps its value, so clear both bits and
	 * rebuild them from every block that owns a capture path; rebuilding
	 * from all of them keeps one stream from clearing the other's order.
	 */
	val &= ~(LVDS_RX_CTL_CH0_RGB_ORDER | LVDS_RX_CTL_CH1_RGB_ORDER);
	for (ch = 0; ch < LVDS_RX_MAX_CH; ch++) {
		if (!lvds_rx_owns_video(lvds, ch))
			continue;
		if (lvds->link[ch].rgb_order != LVDS_RX_ORDER_BGR)
			continue;

		blocks = lvds_rx_image_blocks(lvds, ch);
		if (blocks & BIT(0))
			val |= LVDS_RX_CTL_CH0_RGB_ORDER;
		if (blocks & BIT(1))
			val |= LVDS_RX_CTL_CH1_RGB_ORDER;
	}

	writel(val, lvds->regs + LVDS_RX_CTL);
}

void aic_lvds_rx_qos_set(struct aic_lvds_rx *lvds)
{
	writel((0xC << LVDS_RX_QOS2_SHIFT) |
	       (0xA << LVDS_RX_QOS1_SHIFT) |
	       (0x6 << LVDS_RX_QOS0_SHIFT) |
	       (96 << LVDS_RX_QOS_LVL1_SHIFT) | 48,
	       lvds->regs + LVDS_RX_QOS_CFG);
}

int aic_lvds_rx_set_size(struct aic_lvds_rx *lvds, u32 ch)
{
	struct v4l2_pix_format_mplane *fmt = &lvds->link[ch].fmt;
	u32 width = fmt->width;
	u32 height = fmt->height;
	u32 stride = fmt->plane_fmt[0].bytesperline;
	u32 val, blocks, i;

	if (!width || width > LVDS_RX_MAX_WIDTH ||
	    !height || height > LVDS_RX_MAX_HEIGHT || !stride) {
		dev_err(lvds->dev, "CH%u: invalid size %ux%u, stride %u\n",
			ch, width, height, stride);
		return -EINVAL;
	}

	val = LVDS_RX_OUT_HOR_NUM(width);

	blocks = lvds_rx_image_blocks(lvds, ch);
	for (i = 0; i < LVDS_RX_MAX_CH; i++) {
		if (!(blocks & BIT(i)))
			continue;

		writel(val, lvds->regs + LVDS_RX_OUT_HOR_SIZE(i));

		/* Output vertical size: VER_NUM = height - 1 */
		writel(LVDS_RX_OUT_VER_NUM(height),
		       lvds->regs + LVDS_RX_OUT_VER_SIZE(i));

		/* Line stride in bytes */
		writel(stride, lvds->regs + LVDS_RX_OUT_LINE_STRIDE(i));
	}

	return 0;
}

int aic_lvds_rx_update_buf_addr(struct aic_lvds_rx *lvds, u32 ch,
				struct aic_lvds_rx_buf *buf)
{
	if (!buf->paddr) {
		dev_err(lvds->dev, "CH%u: buffer address is 0\n", ch);
		return -EINVAL;
	}

	writel(buf->paddr, lvds->regs + LVDS_RX_OUT_ADDR_BUF(ch));
	return 0;
}

void aic_lvds_rx_update_ctl(struct aic_lvds_rx *lvds, u32 ch)
{
	u32 blocks = lvds_rx_image_blocks(lvds, ch);
	u32 i;

	for (i = 0; i < LVDS_RX_MAX_CH; i++)
		if (blocks & BIT(i))
			writel(1, lvds->regs + LVDS_RX_UPDATE_CTL(i));
}

void aic_lvds_rx_record_mode(struct aic_lvds_rx *lvds, u32 ch)
{
	writel(LVDS_RX_OUT_VIDEO_CTL | 0x3,
	       lvds->regs + LVDS_RX_OUT_FRA_NUM(ch));
}

u32 aic_lvds_rx_read_addr(struct aic_lvds_rx *lvds, u32 ch)
{
	return readl(lvds->regs + LVDS_RX_READ_ADDR(ch));
}

u32 aic_lvds_rx_current_frame(struct aic_lvds_rx *lvds, u32 ch)
{
	return readl(lvds->regs + LVDS_RX_CURRENT_FRAME(ch));
}
