// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 * Authors:  Zixuan Zhou <zixuan.zhou@artinchip.com>
 */

#include <common.h>
#include <linux/errno.h>
#include <linux/iopoll.h>
#include <artinchip/artinchip_fb.h>
#include "artinchip_reg_util.h"
#include "artinchip_de_hw.h"

int de_top_enable(void __iomem *base)
{
	u32 val;
	int ret;

	reg_write(base + DE_CTRL, 0x1);

	ret = readl_poll_timeout(base + TOP_INT_STATUS, val,
				 val & DE_INIT_DONE_STATUS, DE_TIMEOUT_US);
	if (ret) {
		pr_err("Timeout waiting DE init done\n");
		return ret;
	}

	reg_write(base + TOP_INT_STATUS, val);
	reg_write(base + CQ_PRIORITY, 0x10);
	return 0;
}

void de_port_layer_select(void __iomem *base, u32 port, u32 layer_mask)
{
	reg_write(base + PORT_LAYER_SEL(port), layer_mask);
}

void de_config_update_enable(void __iomem *base, u32 port)
{
	reg_write(base + CONFIG_UPDATE(port), DE_CONFIG_UPDATE_EN);
}

void de_composer_config(void __iomem *base, u32 port, u32 w, u32 h,
			u32 layer_order)
{
	reg_write(base + COMP_CTRL(port),
		  COMP_DE_P_MUL(0) | COMP_BG_BLEND_EN(0));
	reg_write(base + COMP_LAYER_ORDER(port), layer_order);
	reg_write(base + COMP_BG_COLOR(port),
		  COMP_BG_COLOR_SET(0x00, 0x00, 0x00));
	reg_write(base + COMP_OUTPUT_SIZE(port),
		  COMP_OUTPUT_SIZE_SET(w, h));

	reg_write(base + MIX_ALPHA_CTRL(port, 0),
		  COMP_MIX_DST_FACTOR_MODE(3) | COMP_MIX_SRC_FACTOR_MODE(1));
	reg_write(base + MIX_ALPHA_CTRL(port, 1),
		  COMP_MIX_DST_FACTOR_MODE(3) | COMP_MIX_SRC_FACTOR_MODE(1));
	reg_write(base + MIX_ALPHA_CTRL(port, 2),
		  COMP_MIX_DST_FACTOR_MODE(3) | COMP_MIX_SRC_FACTOR_MODE(1));
}

void de_composer_bg_enable(void __iomem *base, u32 port, u32 enable,
			      u8 r, u8 g, u8 b)
{
	u32 ctrl = reg_read(base + COMP_CTRL(port));

	if (enable)
		ctrl |= COMP_BG_BLEND_EN(1);
	else
		ctrl &= ~COMP_BG_BLEND_EN(1);

	reg_write(base + COMP_CTRL(port), ctrl);
	reg_write(base + COMP_BG_COLOR(port), COMP_BG_COLOR_SET(r, g, b));
}

void de_config_timing(void __iomem *base, u32 port,
			 u32 active_w, u32 active_h,
			 u32 hfp, u32 hbp, u32 vfp, u32 vbp,
			 u32 hsync, u32 vsync, bool h_pol, bool v_pol)
{

	reg_write(base + OUT_TIMING_INT(port), 0);
	reg_write(base + OUT_TIMING_INT_STATUS(port), 0xffffffff);
	reg_write(base + OUT_TIMING_LINE_SET(port),
		  TIMING_LINE_SET_PREFETCH_LINE(0x2) |
		  TIMING_LINE_SET_INT_LINE(0));
	reg_write(base + OUT_TIMING_ACTIVE_SIZE(port),
		  TIMING_ACTIVE_SIZE_SET(active_w, active_h));
	reg_write(base + OUT_TIMING_H_PORCH(port),
		  TIMING_H_PORCH_SET(hfp, hbp));
	reg_write(base + OUT_TIMING_V_PORCH(port),
		  TIMING_V_PORCH_SET(vfp, vbp));
	reg_write(base + OUT_TIMING_SYNC_PLUSE(port),
		  TIMING_SYNC_PLUSE_SET_H_V(hsync, vsync));
	reg_write(base + OUT_TIMING_POL_SET(port),
		  TIMING_POL_SET_H_V(h_pol, v_pol));
}

void de_timing_enable(void __iomem *base, u32 port, bool interlace, u32 enable)
{
	u32 val;
	int ret;

	if (enable) {
		reg_write(base + CMDQ_CONFIG(port), CQ_RDY(1));
		reg_write(base + OUT_TIMING_CTRL(port),
			  TIMING_EN | (interlace ? TIMING_FILED_MODE(1) : 0));

		ret = readl_poll_timeout(base + OUT_TIMING_INT_STATUS(port),
			val, val & TIMING_INT_CQ_FINISH, 100000);
		if (ret)
			printf("de port%u: cmdq finish timeout\n", port);

		reg_set_bit(base + OUT_TIMING_INT_STATUS(port), TIMING_INT_CQ_FINISH);
	} else {
		reg_clr_bit(base + OUT_TIMING_CTRL(port), TIMING_EN);
	}
}

void de_set_csc(void __iomem *base, u32 port, u32 color_space)
{
	u32 val;

	/* The RGB -> YUV coefficients follow the selected color space */
	val = reg_read(base + POST_CTRL(port));
	val &= ~POST_CSC_COLOR_SPACE_MASK;
	val |= POST_CSC_EN(1) | POST_CSC_COLOR_SPACE(color_space);
	reg_write(base + POST_CTRL(port), val);
}

void de_layer_config(void __iomem *base, u32 layer, u32 rect,
			enum aic_pixel_format format,
			u32 w, u32 h, u32 x_offset, u32 y_offset,
			u32 stride, u32 addr)
{
	u32 ctrl;

	ctrl = LAYER_G_ALPHA(255) |
	       LAYER_PRE_MUL_EN(0) |
	       LAYER_ALPHA_EN(1) |
	       LAYER_FORMAT(format) |
	       LAYER_ALPHA_MODE(LAYER_ALPHA_MODE_PIXEL) |
	       LAYER_EN(1);
	reg_write(base + LAYER_CTRL(layer), ctrl);
	reg_write(base + LAYER_SIZE(layer), LAYER_SIZE_SET(w, h));
	reg_write(base + LAYER_BG_COLOR(layer),
		  LAYER_BG_COLOR_SET(0x00, 0x00, 0x00));
	reg_write(base + LAYER_CK(layer), LAYER_COLOR_KEY(0x00, 0x00, 0x00));
	reg_write(base + LAYER_OFFSET(layer),
		  LAYER_OFFSET_SET(x_offset, y_offset));
	reg_write(base + LAYER_RECT_CTRL(layer),
		  LAYER_RECT_Z_ORDER_DEFAULT | LAYER_RECT_EN(1, rect));

	reg_write(base + LAYER_RECT_INPUT_SIZE(layer, rect),
		  LAYER_RECT_SIZE_SET(w, h));
	reg_write(base + LAYER_RECT_OFFSET(layer, rect),
		  LAYER_RECT_OFFSET_SET(0, 0));
	reg_write(base + LAYER_RECT_STRIDE(layer, rect),
		  LAYER_RECT_STRIDE_SET(stride, 0));
	reg_write(base + LAYER_RECT_ALPHA_CTRL(layer, rect),
		  LAYER_RECT_G_ALPHA(255) |
		  LAYER_RECT_ALPHA_MODE(LAYER_ALPHA_MODE_PIXEL));
	reg_write(base + LAYER_RECT_LOW_ADDR0(layer, rect), addr);
	reg_write(base + LAYER_RECT_HIGH_ADDR(layer, rect), 0);
}

void de_set_dither(void __iomem *base, u32 port,
		      u32 r_depth, u32 g_depth, u32 b_depth, u32 enable)
{
	if (enable) {
		reg_write(base + OUTPUT_COLOR_DEPTH(port),
			  OUTPUT_COLOR_DEPTH_SET(r_depth, g_depth, b_depth));
		reg_set_bit(base + DITHER_RAND_SEED(port), RAND_DITHER_EN(1));
		reg_set_bit(base + POST_CTRL(port), POST_DITHER_EN(1));
	} else {
		reg_clr_bit(base + POST_CTRL(port), POST_DITHER_EN(1));
		reg_clr_bit(base + DITHER_RAND_SEED(port), RAND_DITHER_EN(1));
		reg_write(base + OUTPUT_COLOR_DEPTH(port), 0);
	}
}

void de_layer_disable(void __iomem *base, u32 layer)
{
	reg_write(base + LAYER_CTRL(layer), 0);
	reg_write(base + LAYER_RECT_CTRL(layer), 0);
}
