/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 * Authors:  Zixuan Zhou <zixuan.zhou@artinchip.com>
 */

#ifndef _ARTINCHIP_DE_HW_H_
#define _ARTINCHIP_DE_HW_H_

#include <linux/bitops.h>
#include <linux/io.h>
#include <linux/types.h>
#include <artinchip/artinchip_fb.h>

#define MAX_RECT_NUM                     4
#define MAX_LAYER_NUM                    4
#define MAX_PORT_NUM                     2

#define DE_TIMEOUT_US                    1000000

/* Top-level registers */
#define TOP_BASE                         0x0000
#define LAYER_PROC(n)                    (TOP_BASE + 0x1000 + 0x1000 * (n))
#define DISP_PROC(n)                     (TOP_BASE + 0x10000 + 0x1000 * (n))

#define DE_CTRL                          (TOP_BASE + 0x000)
#define TOP_INT                          (TOP_BASE + 0x004)
#define TOP_INT_STATUS                   (TOP_BASE + 0x008)
#define CQ_PRIORITY                      (TOP_BASE + 0x00C)
#define PORT_LAYER_SEL(n)                (TOP_BASE + 0x10 + 0x4 * (n))

/* Port n CMDQ block starts at 0x20*(n+1); CONFIG is +0x008 */
#define CMDQ_CONFIG(n)                   (TOP_BASE + 0x20 * ((n) + 1) + 0x008)
#define DE_VER_ID                        (TOP_BASE + 0xFFC)

/* Layer registers */
#define LAYER_CTRL(n)                    (LAYER_PROC(n) + 0x000)
#define LAYER_SIZE(n)                    (LAYER_PROC(n) + 0x004)
#define LAYER_BG_COLOR(n)                (LAYER_PROC(n) + 0x008)
#define LAYER_CK(n)                      (LAYER_PROC(n) + 0x00C)
#define LAYER_OFFSET(n)                  (LAYER_PROC(n) + 0x010)
#define LAYER_RECT_CTRL(n)               (LAYER_PROC(n) + 0x014)
#define LAYER_RECT_INPUT_SIZE(n, r)      (LAYER_PROC(n) + 0x020 + (r) * 0x10)
#define LAYER_RECT_OFFSET(n, r)          (LAYER_PROC(n) + 0x024 + (r) * 0x10)
#define LAYER_RECT_STRIDE(n, r)          (LAYER_PROC(n) + 0x028 + (r) * 0x10)
#define LAYER_RECT_ALPHA_CTRL(n, r)      (LAYER_PROC(n) + 0x02C + (r) * 0x10)
#define LAYER_RECT_LOW_ADDR0(n, r)       (LAYER_PROC(n) + 0x060 + (r) * 0x10)
#define LAYER_RECT_LOW_ADDR1(n, r)       (LAYER_PROC(n) + 0x064 + (r) * 0x10)
#define LAYER_RECT_LOW_ADDR2(n, r)       (LAYER_PROC(n) + 0x068 + (r) * 0x10)
#define LAYER_RECT_HIGH_ADDR(n, r)       (LAYER_PROC(n) + 0x06C + (r) * 0x10)

/* Composer / output registers */
#define COMP_CTRL(n)                     (DISP_PROC(n) + 0x000)
#define COMP_LAYER_ORDER(n)              (DISP_PROC(n) + 0x004)
#define COMP_BG_COLOR(n)                 (DISP_PROC(n) + 0x008)
#define COMP_OUTPUT_SIZE(n)              (DISP_PROC(n) + 0x00C)
#define MIX_ALPHA_CTRL(n, m)             (DISP_PROC(n) + 0x010 + (m) * 4)
#define OUT_TIMING_CTRL(n)               (DISP_PROC(n) + 0x100)
#define OUT_TIMING_INT(n)                (DISP_PROC(n) + 0x104)
#define OUT_TIMING_INT_STATUS(n)         (DISP_PROC(n) + 0x108)
#define OUT_TIMING_LINE_SET(n)           (DISP_PROC(n) + 0x10C)
#define OUT_TIMING_ACTIVE_SIZE(n)        (DISP_PROC(n) + 0x110)
#define OUT_TIMING_H_PORCH(n)            (DISP_PROC(n) + 0x114)
#define OUT_TIMING_V_PORCH(n)            (DISP_PROC(n) + 0x118)
#define OUT_TIMING_SYNC_PLUSE(n)         (DISP_PROC(n) + 0x11C)
#define OUT_TIMING_POL_SET(n)            (DISP_PROC(n) + 0x120)
#define CONFIG_UPDATE(n)                 (DISP_PROC(n) + 0x130)
#define COLOR_BAR_CTRL(n)                (DISP_PROC(n) + 0x134)
#define OUT_DEBUG_COLOR(n)               (DISP_PROC(n) + 0x138)
#define CRC_CTRL(n)                      (DISP_PROC(n) + 0x140)
#define POST_CTRL(n)                     (DISP_PROC(n) + 0x200)
#define DITHER_RAND_SEED(n)              (DISP_PROC(n) + 0x204)
#define OUTPUT_COLOR_DEPTH(n)            (DISP_PROC(n) + 0x20C)

/* QoS registers — one per layer */
#define QOS_CONFIG(n)                    (DISP_PROC(0) + 0x300 + (n) * 0x4)

/* Top-level control bits */
#define DE_CTRL_EN                        BIT(0)
#define DE_INIT_DONE_STATUS               BIT(31)
#define DE_CONFIG_UPDATE_EN               BIT(0)
#define TIMING_EN                         BIT(0)

/* CMDQ / CRC control */
#define CQ_RDY(x)                         (((x) & 0x1U) << 31)
#define CRC_EN(x)                         (((x) & 0x1U) << 31)

/* Layer control */
#define LAYER_G_ALPHA(x)                  (((x) & 0xff)  << 24)
#define LAYER_ALPHA_MODE(x)               (((x) & 0x3)   << 22)
#define LAYER_PRE_MUL_EN(x)               (((x) & 0x1)   << 20)
#define LAYER_FORMAT(x)                   (((x) & 0x3f)  << 8)
#define LAYER_ALPHA_EN(x)                 (((x) & 0x1)   << 2)
#define LAYER_EN(x)                       (((x) & 0x1)   << 0)
#define LAYER_CTRL_FORMAT_MASK            GENMASK(14, 8)

#define LAYER_RECT_EN(x, r)               (((x) & 0x1)  << (r))
#define LAYER_RECT_Z_ORDDER_SET(i, x)     (((x) & 0xf)  << ((i) * 4 + 16))
#define LAYER_RECT_G_ALPHA(x)             (((x) & 0xffU) << 24)
#define LAYER_RECT_ALPHA_MODE(x)          (((x) & 0x3)  << 22)

#define LAYER_ALPHA_MODE_PIXEL            0
#define LAYER_ALPHA_MODE_GLOBAL           1

#define LAYER_RECT_Z_ORDER_DEFAULT        0x32100000

#define LAYER_SIZE_SET(w, h) \
	(((((h) - 1) & 0x1fff) << 16) | \
	 ((((w) - 1) & 0x1fff) << 0))

#define LAYER_BG_COLOR_SET(r, g, b) \
	((((r) & 0xf) << 16) | \
	 (((g) & 0xf) << 8)  | \
	 (((b) & 0xf) << 0))

#define LAYER_COLOR_KEY(r, g, b) \
	((((r) & 0xf) << 16) | \
	 (((g) & 0xf) << 8)  | \
	 (((b) & 0xf) << 0))

#define LAYER_OFFSET_SET(x, y) \
	((((y) & 0x1fff) << 16) | \
	 (((x) & 0x1fff) << 0))

#define LAYER_RECT_SIZE_SET(w, h) \
	(((((h) - 1) & 0x1fff) << 16) | \
	 ((((w) - 1) & 0x1fff) << 0))

#define LAYER_RECT_OFFSET_SET(x, y) \
	((((y) & 0x1fff) << 16) | \
	 (((x) & 0x1fff) << 0))

#define LAYER_RECT_STRIDE_SET(x, y) \
	((((y) & 0xffff) << 16) | \
	 (((x) & 0xffff) << 0))

/* Timing interrupt mask bits */
#define TIMING_INT_V_BLANK                BIT(0)
#define TIMING_INT_UNDERFLOW              BIT(2)
#define TIMING_INT_CQ_FINISH              BIT(4)
#define TIMING_INT_CQ_ERROR               BIT(5)
#define TIMING_INT_ENABLE_DEFAULT \
	(TIMING_INT_CQ_ERROR   | \
	 TIMING_INT_CQ_FINISH  | \
	 TIMING_INT_UNDERFLOW  | \
	 TIMING_INT_V_BLANK)

/* Composer control */
#define COMP_DE_P_MUL(x)                  (((x) & 0x1) << 23)
#define COMP_BG_BLEND_EN(x)               (((x) & 0x1) << 0)
#define COMP_BG_COLOR_SET(r, g, b) \
	((((r) & 0xff) << 16) | \
	 (((g) & 0xff) << 8)  | \
	 (((b) & 0xff) << 0))

#define COMP_OUTPUT_SIZE_SET(w, h) \
	(((((h) - 1) & 0x1fff) << 16) | \
	 ((((w) - 1) & 0x1fff) << 0))

#define COMP_MIX_DST_FACTOR_MODE(x)       (((x) & 0x7) << 16)
#define COMP_MIX_SRC_FACTOR_MODE(x)       (((x) & 0x7) << 0)

/* Timing control */
#define TIMING_LINE_SET_PREFETCH_LINE(x)  (((x) & 0x1fff) << 16)
#define TIMING_LINE_SET_INT_LINE(x)       (((x) & 0x1fff))

#define TIMING_ACTIVE_SIZE_SET(w, h) \
	(((((h) - 1) & 0x1fff) << 16) | \
	 ((((w) - 1) & 0x1fff) << 0))

#define TIMING_H_PORCH_SET(f, b) \
	((((b) & 0x1fff) << 16) | \
	 (((f) & 0x1fff) << 0))

#define TIMING_V_PORCH_SET(f, b) \
	((((b) & 0x1fff) << 16) | \
	 (((f) & 0x1fff) << 0))

#define TIMING_SYNC_PLUSE_SET_H_V(h, v) \
	((((v) & 0x7ff) << 16) | \
	 (((h) & 0x7ff) << 0))

#define TIMING_POL_SET_H_V(h, v) \
	((((v) & 0x1) << 1) | \
	 (((h) & 0x1) << 0))

/* Interlaced (field based) output */
#define TIMING_FILED_MODE(x)              (((x) & 0x1) << 24)

#define POST_CSC_COLOR_SPACE_MASK         GENMASK(6, 5)
#define POST_CSC_COLOR_SPACE(x)           (((x) & 0x3) << 5)
#define POST_CSC_EN(x)                    (((x) & 0x1) << 4)

/* Color debug / dither */
#define COLOR_DEBUG_MODE(x)               (((x) & 0x7) << 0)
#define POST_DITHER_EN(x)                 (((x) & 0x1) << 0)
#define RAND_DITHER_EN(x)                 (((x) & 0x1) << 31)
#define OUTPUT_COLOR_DEPTH_SET(r, g, b) \
	((((r) & 0x3) << 16) | \
	 (((g) & 0x3) << 8)  | \
	 ((b) & 0x3))

/* QoS register field packing */
#define QOS_GREEN_MASK                    GENMASK(31, 28)
#define QOS_GREEN(x)                      (((x) & 0xf)   << 28)
#define QOS_HIGH_MASK                     GENMASK(25, 16)
#define QOS_HIGH(x)                       (((x) & 0x3ff) << 16)
#define QOS_RED_MASK                      GENMASK(15, 12)
#define QOS_RED(x)                        (((x) & 0xf)   << 12)
#define QOS_LOW_MASK                      GENMASK(9, 0)
#define QOS_LOW(x)                        (((x) & 0x3ff) << 0)

#define QOS_SET(g, h, r, l) \
	(QOS_GREEN(g) | QOS_HIGH(h) | QOS_RED(r) | QOS_LOW(l))

/* -------------------- function declarations -------------------- */

int  de_top_enable(void __iomem *base);
void de_port_layer_select(void __iomem *base, u32 port, u32 layer_mask);
void de_config_update_enable(void __iomem *base, u32 port);
void de_composer_config(void __iomem *base, u32 port, u32 w, u32 h,
					u32 layer_order);
void de_composer_bg_enable(void __iomem *base, u32 port, u32 enable,
					u8 r, u8 g, u8 b);
void de_config_timing(void __iomem *base, u32 port,
					u32 active_w, u32 active_h,
					u32 hfp, u32 hbp, u32 vfp, u32 vbp,
					u32 hsync, u32 vsync, bool h_pol, bool v_pol);
void de_timing_enable(void __iomem *base, u32 port, bool interlace, u32 enable);
void de_set_csc(void __iomem *base, u32 port, u32 color_space);
void de_set_dither(void __iomem *base, u32 port,
					u32 r_depth, u32 g_depth, u32 b_depth, u32 enable);
void de_set_qos(void __iomem *base);
void de_layer_config(void __iomem *base, u32 layer, u32 rect,
					enum aic_pixel_format format,
					u32 w, u32 h, u32 x_offset, u32 y_offset,
					u32 stride, u32 addr);
void de_layer_disable(void __iomem *base, u32 layer);

#endif /* _ARTINCHIP_DE_HW_H_ */
