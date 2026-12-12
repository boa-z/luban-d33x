// SPDX-License-Identifier: GPL-2.0-only
/*
 * The HAL driver of ArtInChip DIT controller.
 *
 * Copyright (C) 2025 ArtInChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#include <linux/io.h>

#include "aic_dit.h"

static inline u32 dit_read(struct aic_dit_dev *dit, u32 reg)
{
	return readl(dit->regs + reg);
}

static inline void dit_write(struct aic_dit_dev *dit, u32 reg, u32 val)
{
	writel(val, dit->regs + reg);
}

void dit_setbits(struct aic_dit_dev *dit, u32 reg, u32 val, u32 mask, u32 shift)
{
	writel_bits(val, mask, shift, dit->regs + reg);
}

void dit_clrbits(struct aic_dit_dev *dit, u32 reg, u32 mask)
{
	writel_clrbits(mask, dit->regs + reg);
}

void dit_enable(struct aic_dit_dev *dit)
{
	writel_bit(DIT_CTRL_EN, dit->regs + DIT_CTRL);
}

void dit_reset(struct aic_dit_dev *dit)
{
	writel_clrbit(DIT_CTRL_EN, dit->regs + DIT_CTRL);
}

void dit_start(struct aic_dit_dev *dit)
{
	writel_bit(DIT_CTRL_START, dit->regs + DIT_CTRL);
}

void dit_stop(struct aic_dit_dev *dit)
{
	writel_clrbit(DIT_CTRL_START, dit->regs + DIT_CTRL);
}

void dit_mot_det_enable(struct aic_dit_dev *dit, bool enable)
{
	if (enable)
		writel_bit(DIT_CTRL_MOTION_DETECT_EN, dit->regs + DIT_CTRL);
	else
		writel_clrbit(DIT_CTRL_MOTION_DETECT_EN, dit->regs + DIT_CTRL);
}

void dit_bot_base_enable(struct aic_dit_dev *dit, bool enable)
{
	if (enable)
		writel_bit(DIT_CTRL_BOT_BASE_EN, dit->regs + DIT_CTRL);
	else
		writel_clrbit(DIT_CTRL_BOT_BASE_EN, dit->regs + DIT_CTRL);
}

void dit_fmt_set(struct aic_dit_dev *dit,
		 enum dit_io_fmt src, enum dit_io_fmt dst)
{
	writel_bits((u32)src,
		    DIT_CTRL_INPUT_FORMAT_MASK, DIT_CTRL_INPUT_FORMAT_SHIFT,
		    dit->regs + DIT_CTRL);
	writel_bits((u32)dst,
		    DIT_CTRL_OUTPUT_FORMAT_MASK, DIT_CTRL_OUTPUT_FORMAT_SHIFT,
		    dit->regs + DIT_CTRL);
}

int dit_int_clr(struct aic_dit_dev *dit)
{
	int sta = dit_read(dit, DIT_INT_STA);

	dit_write(dit, DIT_INT_STA, sta);
	return sta;
}

void dit_int_enable(struct aic_dit_dev *dit, bool enable)
{
	if (enable)
		dit_write(dit, DIT_INT_EN, DIT_INT_FRAME_FINISH | DIT_INT_ERR);
	else
		dit_write(dit, DIT_INT_EN, 0);
}

u32 dit_cycle_get(struct aic_dit_dev *dit)
{
	return dit_read(dit, DIT_CYCLE);
}

u32 dit_size_set(struct aic_dit_dev *dit, u16 w, u16 h)
{
	if (!w || !h)
		return -1;

	dit_write(dit, DIT_SIZE, (h << DIT_SIZE_HEIGHT_SHIFT) | w);
	dit_write(dit, DIT_FLAG_STRIDE, ALIGN(w, 8) >> 3);
	return 0;
}

u32 dit_stride_set(struct aic_dit_dev *dit, u32 reg, u16 stride0, u16 stride1)
{
	if (!stride0 || !stride1)
		return -1;

	dit_write(dit, reg, (stride1 << DIT_STRIDE1_SHIFT) | stride0);
	return 0;
}

u32 dit_in_stride_set(struct aic_dit_dev *dit, u16 stride0, u16 stride1)
{
	return dit_stride_set(dit, DIT_IN_STRIDE, stride0, stride1);
}

u32 dit_buf_set(struct aic_dit_dev *dit, u32 reg, u32 buf0, u32 buf1, u32 buf2)
{
	if (!buf0)
		return -1;

	dit_write(dit, reg, buf0);
	if (buf1)
		dit_write(dit, reg + 4, buf1);
	if (buf2)
		dit_write(dit, reg + 8, buf2);
	return 0;
}

u32 dit_in_buf_set(struct aic_dit_dev *dit, u32 buf0, u32 buf1, u32 buf2)
{
	return dit_buf_set(dit, DIT_IN_LOW_ADDR0, buf0, buf1, buf2);
}

u32 dit_pre_buf_set(struct aic_dit_dev *dit, u32 buf0, u32 buf1, u32 buf2)
{
	return dit_buf_set(dit, DIT_PRE_LOW_ADDR0, buf0, buf1, buf2);
}

u32 dit_out_stride_set(struct aic_dit_dev *dit, u16 stride0, u16 stride1)
{
	return dit_stride_set(dit, DIT_OUT_STRIDE, stride0, stride1);
}

u32 dit_out_buf_set(struct aic_dit_dev *dit, u32 buf0, u32 buf1)
{
	return dit_buf_set(dit, DIT_OUT_LOW_ADDR0, buf0, buf1, 0);
}

u32 dit_flag_buf_set(struct aic_dit_dev *dit, u32 pre, u32 out)
{
	return dit_buf_set(dit, DIT_PRE_FLAG_LOW_ADDR, pre, out, 0);
}

void dit_lut_set(struct aic_dit_dev *dit)
{
	struct dit_lut {
		u32 reg;
		u32 val;
	} lut_data[] = {
		{0x60, 0x0264060a},
		{0x64, 0x425356f9},
		{0x68, 0x41cc298e},
		{0x6c, 0x03375672},
		{0x70, 0x12c140c8},
		{0x74, 0x0037050a},
		{0x78, 0x664c20a0},
		{0x7c, 0x0032017c},
	};
	int i;

	for (i = 0; i < ARRAY_SIZE(lut_data); i++)
		dit_write(dit, lut_data[i].reg, lut_data[i].val);
}

static void dit_qos_reg_set(struct aic_dit_dev *dit, u32 reg, u32 ost,
			    u32 lvl0, u32 lvl1, u32 qos0, u32 qos1, u32 qos2)
{
	dit_write(dit, reg,
		  ost << DIT_DMA_OUTSTANDING_SHIFT |
		  qos2 << DIT_DMA_QOS2_SHIFT |
		  qos1 << DIT_DMA_QOS1_SHIFT |
		  qos0 << DIT_DMA_QOS0_SHIFT |
		  lvl1 << DIT_DMA_LVL1_SHIFT | lvl0);
}

void dit_qos_set(struct aic_dit_dev *dit)
{
#ifdef CONFIG_VIDEO_ARTINCHIP_DIT_V11
	dit_qos_reg_set(dit, DIT_RDMA0_CTRL, 3, 16, 48, 0x6, 0x4, 0x2);
	dit_qos_reg_set(dit, DIT_RDMA1_CTRL, 3, 16, 48, 0x6, 0x4, 0x2);
	dit_qos_reg_set(dit, DIT_WDMA0_CTRL, 3, 48, 16, 0x6, 0x4, 0x2);
#else
	dit_qos_reg_set(dit, DIT_RDMA0_CTRL, 3, 16, 48, 0x2, 0x4, 0x6);
	dit_qos_reg_set(dit, DIT_RDMA1_CTRL, 3, 16, 48, 0x2, 0x4, 0x6);
	dit_qos_reg_set(dit, DIT_WDMA0_CTRL, 3, 16, 48, 0x2, 0x4, 0x6);
#endif
}


u32 dit_mot_cnt_get(struct aic_dit_dev *dit)
{
	return dit_read(dit, DIT_POINT_CNT);
}
