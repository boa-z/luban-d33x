/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 * Authors:  Huahui <huahui.mai@artinchip.com>
 *	     Ning Fang <ning.fang@artinchip.com>
 */

#ifndef _ARTINCHIP_CRTC_H_
#define _ARTINCHIP_CRTC_H_

#include <linux/bits.h>
#include <linux/bitops.h>
#include <linux/io.h>
#include <linux/types.h>

#include <drm/drm_atomic.h>
#include <drm/drm_atomic_helper.h>
#include <drm/drm_plane_helper.h>
#include <drm/drm_vblank.h>

#include <video/mpp_types.h>
#include <dt-bindings/display/artinchip,aic-disp.h>

#include <artinchip_reg_util.h>

#include "artinchip_disp_enhance.h"

#define MAX_RECT_NUM		4
#define MAX_LAYER_NUM		4
#define MAX_PORT_NUM		2

#define DE_TIMEOUT_US		1000000

struct disp_port {
	struct drm_crtc		crtc;
	unsigned int		id;
	int			irq;
	spinlock_t		irq_lock;

	struct artinchip_de	*de;

	struct cmdq_data	*cmdq;
	wait_queue_head_t	commit;
	bool			commit_finish;
	bool			timing_en;

	u32			uf_cnt;

	unsigned int		mode;
	unsigned int		layer_mask;
	unsigned int		primary_layer;
	bool			output_csc_en;
	unsigned int		output_csc;

	struct {
		struct drm_property	*hue;
		struct drm_property	*saturation;
		struct drm_property	*brightness;
		struct drm_property	*contrast;
	} props;

	struct list_head	plane_list;

	bool			enable;

	struct device_node	*node;

	struct drm_pending_vblank_event     *vblank_event;
	struct artinchip_pending_line_event *line_event;
};

struct artinchip_de {
	struct drm_device	*drm;

	/* Top irq */
	int			irq;
	spinlock_t		irq_lock;

	bool			prepared;
	void __iomem		*regs;

	struct disp_port	ports[MAX_PORT_NUM];
	unsigned int		ports_count;

	ulong			mclk_rate;
	struct clk		*mclk;
	struct reset_control	*reset;
};

struct artinchip_layer_config {
	bool             scale_enable;
	struct mpp_point rect[MAX_RECT_NUM];
	struct mpp_point point;
	struct mpp_size  size;
	struct mpp_size  scale;
};

struct artinchip_crtc_state {
	struct drm_crtc_state   base;
	struct drm_display_mode native_mode;
	struct artinchip_layer_config layer[MAX_LAYER_NUM];
	u32 layer_order;
	u8 active_mask;
	bool takeover_state;

	struct artinchip_disp_enhance disp_enhance;
};

#define to_artinchip_crtc_state(target)\
	container_of(target, struct artinchip_crtc_state, base)

#define crtc_to_disp_port(target) \
	container_of(target, struct disp_port, crtc)

static inline struct artinchip_de *disp_port_to_de(struct disp_port *dp)
{
	return dp->de;
}

static inline bool is_dp_needs_crtc(struct disp_port *dp)
{
	return dp->enable && (dp->mode == DE_PORT_MODE_SINGLE || dp->id == 0);
}

static inline u32 dp_read(struct disp_port *dp, u32 reg)
{
	return reg_read(dp->de->regs + reg);
}

static inline void dp_write(struct disp_port *dp, u32 reg, u32 val)
{
	reg_write(dp->de->regs + reg, val);
}

/* Return the z slot that the layer takes in the default layer order:
 * the primary layer keeps slot 0, the other enabled layers fill the
 * upper slots in ascending id order.
 */
static inline unsigned int
artinchip_de_default_layer_zpos(const struct disp_port *dp,
				unsigned int layer_id)
{
	u32 lower;

	if (layer_id == dp->primary_layer)
		return 0;

	lower = dp->layer_mask & (BIT(layer_id) - 1);
	lower &= ~BIT(dp->primary_layer);

	return 1 + hweight32(lower);
}

static inline u32 artinchip_de_default_layer_order(const struct disp_port *dp)
{
	unsigned int i;
	u32 order = 0;

	for (i = 0; i < MAX_LAYER_NUM; i++) {
		if (!(dp->layer_mask & BIT(i)))
			continue;

		order |= (i & 0xf) << (artinchip_de_default_layer_zpos(dp, i) * 4);
	}

	return order;
}

#define MAX_REG_SIZE                    (0x10000 * 2)

#define DE_BASE_ADDRESS                 (0x18A00000)

/* block base */
#define TOP_BASE                        (0x0000)
#define LAYER_PROC(n)                   (TOP_BASE + 0x1000 + 0x1000 * (n))
#define DISP_PROC(n)                    (TOP_BASE + 0x10000 + 0x1000 * (n))

/* top register */
#define DE_CTRL                         (TOP_BASE + 0x000)
#define TOP_INT                         (TOP_BASE + 0x004)
#define TOP_INT_STATUS                  (TOP_BASE + 0x008)
#define CQ_PRIORITY                     (TOP_BASE + 0x00C)
#define POTR_LAYER_SEL(n)               (TOP_BASE + 0x10 + 0x4 * (n))
#define CMDQ_HEADER_LOW_ADDR(n)         (TOP_BASE + 0x20 * ((n) + 1) + 0x000)
#define CMDQ_HEADER_HIGH_ADDR(n)        (TOP_BASE + 0x20 * ((n) + 1) + 0x004)
#define CMDQ_CONFIG(n)                  (TOP_BASE + 0x20 * ((n) + 1) + 0x008)
#define CQ_WAIT_CNT(n)                  (TOP_BASE + 0x20 * ((n) + 1) + 0x00C)

#define WB_CTRL                         (TOP_BASE + 0x100)
#define WB_OFFSET                       (TOP_BASE + 0x104)
#define WB_STRIDE                       (TOP_BASE + 0x108)
#define WB_INPUT_SIZE                   (TOP_BASE + 0x10C)
#define WB_CUR_LOW_ADDR0                (TOP_BASE + 0x110)
#define WB_CUR_LOW_ADDR1                (TOP_BASE + 0x114)
#define WB_CUR_HIGH_ADDR                (TOP_BASE + 0x118)
#define WB_NEXT_LOW_ADDR0               (TOP_BASE + 0x11C)
#define WB_NEXT_LOW_ADDR1               (TOP_BASE + 0x120)
#define WB_NEXT_HIGH_ADDR               (TOP_BASE + 0x124)

#define WB_SCALER_CTRL                  (TOP_BASE + 0x130)
#define WB_OUTPUT_SIZE                  (TOP_BASE + 0x134)
#define WB_CH0_H_INIT_PHASE             (TOP_BASE + 0x138)
#define WB_CH0_H_RATIO                  (TOP_BASE + 0x13C)
#define WB_CH0_V_INIT_PHASE             (TOP_BASE + 0x140)
#define WB_CH0_V_RATIO                  (TOP_BASE + 0x144)
#define WB_CH1_H_INIT_PHASE             (TOP_BASE + 0x148)
#define WB_CH1_H_RATIO                  (TOP_BASE + 0x14C)
#define WB_CH1_V_INIT_PHASE             (TOP_BASE + 0x150)
#define WB_CH1_V_RATIO                  (TOP_BASE + 0x154)

#define QOS_CQ                          (TOP_BASE + 0x400)
#define QOS_WB_P0                       (TOP_BASE + 0x410)
#define QOS_WB_P1                       (TOP_BASE + 0x414)

#define QOS_LAYER_P0(n)                 (TOP_BASE + 0x440 + 0x10 * (n))
#define QOS_LAYER_P1(n)                 (TOP_BASE + 0x444 + 0x10 * (n))
#define QOS_LAYER_P2(n)                 (TOP_BASE + 0x448 + 0x10 * (n))
#define QOS_LAYER_HIST(n)               (TOP_BASE + 0x44C + 0x10 * (n))
#define DE_TOP_OUTSTANDING              (TOP_BASE + 0x480)

#define DE_VER_ID                       (TOP_BASE + 0xFFC)

#define QOS_DMAR_LVL0(x)                (((x) & 0xff) << 0)
#define QOS_DMAR_LVL1(x)                (((x) & 0xff) << 8)
#define QOS_DMAR_QOS0(x)                (((x) & 0xf) << 16)
#define QOS_DMAR_QOS1(x)                (((x) & 0xf) << 20)
#define QOS_DMAR_QOS2(x)                (((x) & 0xf) << 24)
#define QOS_DMAR_OUTSTANDING(x)         (((x) & 0xf) << 28)

#define QOS_WQ_THR0(x)                  (((x) & 0xff) << 0)
#define QOS_WQ_THR1(x)                  (((x) & 0xff) << 8)
#define QOS_RQ_THR0(x)                  (((x) & 0xff) << 16)
#define QOS_RQ_THR1(x)                  (((x) & 0xff) << 24)

#define LAYER_CTRL(n)                   (LAYER_PROC(n) + 0x000)
#define LAYER_SIZE(n)                   (LAYER_PROC(n) + 0x004)
#define LAYER_BG_COLOR(n)               (LAYER_PROC(n) + 0x008)
#define LAYER_CK(n)                     (LAYER_PROC(n) + 0x00C)
#define LAYER_OFFSET(n)                 (LAYER_PROC(n) + 0x010)
#define LAYER_RECT_CTRL(n)              (LAYER_PROC(n) + 0x014)
#define LAYER_RECT_INPUT_SIZE(n, r)     (LAYER_PROC(n) + 0x020 + (r) * 0x10)
#define LAYER_RECT_OFFSET(n, r)         (LAYER_PROC(n) + 0x024 + (r) * 0x10)
#define LAYER_RECT_STRIDE(n, r)         (LAYER_PROC(n) + 0x028 + (r) * 0x10)
#define LAYER_RECT_ALPHA_CTRL(n, r)     (LAYER_PROC(n) + 0x02C + (r) * 0x10)
#define LAYER_RECT_LOW_ADDR0(n, r)      (LAYER_PROC(n) + 0x060 + (r) * 0x10)
#define LAYER_RECT_LOW_ADDR1(n, r)      (LAYER_PROC(n) + 0x064 + (r) * 0x10)
#define LAYER_RECT_LOW_ADDR2(n, r)      (LAYER_PROC(n) + 0x068 + (r) * 0x10)
#define LAYER_RECT_HIGH_ADDR(n, r)      (LAYER_PROC(n) + 0x06C + (r) * 0x10)

#define LAYER_CSC_COEF(n, r)            (LAYER_PROC(n) + 0x0A0 + (r) * 0x4)

#define SCALER_CTRL(n)                  (LAYER_PROC(n) + 0x100)
#define SCALER_OUTPUT_SIZE(n)           (LAYER_PROC(n) + 0x104)
#define SCALER_CH0_H_INIT_PHASE(n)      (LAYER_PROC(n) + 0x108)
#define SCALER_CH0_H_RATIO(n)           (LAYER_PROC(n) + 0x10C)
#define SCALER_CH0_V_INIT_PHASE(n)      (LAYER_PROC(n) + 0x110)
#define SCALER_CH0_V_RATIO(n)           (LAYER_PROC(n) + 0x114)
#define SCALER_CH1_H_INIT_PHASE(n)      (LAYER_PROC(n) + 0x118)
#define SCALER_CH1_H_RATIO(n)           (LAYER_PROC(n) + 0x11C)
#define SCALER_CH1_V_INIT_PHASE(n)      (LAYER_PROC(n) + 0x120)
#define SCALER_CH1_V_RATIO(n)           (LAYER_PROC(n) + 0x124)

#define SHARP_CTRL(n)                   (LAYER_PROC(n) + 0x180)
#define SHARP_SHOOT(n)                  (LAYER_PROC(n) + 0x184)
#define SHARP_COR_GAIN(n)               (LAYER_PROC(n) + 0x188)
#define SHARP_VAR_MEAN(n)               (LAYER_PROC(n) + 0x18C)
#define SHARP_SUM_LOW(n)                (LAYER_PROC(n) + 0x190)
#define SHARP_SUM_HIGH(n)               (LAYER_PROC(n) + 0x194)

#define DCI_CTRL(n)                     (LAYER_PROC(n) + 0x200)
#define DCI_GLOBAL_MEAN(n)              (LAYER_PROC(n) + 0x204)
#define DCI_SKIN_HUE(n)                 (LAYER_PROC(n) + 0x208)
#define DCI_SKIN_SV(n)                  (LAYER_PROC(n) + 0x20C)
#define DCI_DIVISOR_0(n)                (LAYER_PROC(n) + 0x210)
#define DCI_DIVISOR_1(n)                (LAYER_PROC(n) + 0x214)
#define DCI_HIST_LOW_ADDR(n)            (LAYER_PROC(n) + 0x218)
#define DCI_HIST_HIGH_ADDR(n)           (LAYER_PROC(n) + 0x21C)
#define DCI_REGION_HUE_MEAN(n, r)       (LAYER_PROC(n) + 0x220 + (r) * 0x4)
#define DCI_GLOBAL_SUM(n)               (LAYER_PROC(n) + 0x230)
#define DCI_GLOBAL_DIFF_SUM_LOW(n)      (LAYER_PROC(n) + 0x234)
#define DCI_GLOBAL_DIFF_SUM_HIGH(n)     (LAYER_PROC(n) + 0x238)
#define DCI_REGION_HUE_DIFF_SUM_HIGH(n) (LAYER_PROC(n) + 0x23C)
#define DCI_REGION_HUE_DIFF_SUM_LOW(n, r) (LAYER_PROC(n) + 0x240 + (r) * 0x4)
#define DCI_REGION_HUE_SUM(n, r)        (LAYER_PROC(n) + 0x260 + (r) * 0x4)
#define DCI_LUT(n, r)                   (LAYER_PROC(n) + 0x300 + (r) * 0x4)

#define CM_HUE(n, r)                    (LAYER_PROC(n) + 0x400 + (r) * 0x4)
#define CM_SAT(n, r)                    (LAYER_PROC(n) + 0x440 + (r) * 0x4)
#define CM_VAL(n, r)                    (LAYER_PROC(n) + 0x458 + (r) * 0x4)
#define CM_HGAIN(n, r)                  (LAYER_PROC(n) + 0x480 + (r) * 0x4)
#define CM_SGAIN(n, r)                  (LAYER_PROC(n) + 0x500 + (r) * 0x4)
#define CM_VGAIN(n, r)                  (LAYER_PROC(n) + 0xA80 + (r) * 0x4)

#define COMP_CTRL(n)                    (DISP_PROC(n) + 0x000)
#define COMP_LAYER_ORDER(n)             (DISP_PROC(n) + 0x004)
#define COMP_BG_COLOR(n)                (DISP_PROC(n) + 0x008)
#define COMP_OUTPUT_SIZE(n)             (DISP_PROC(n) + 0x00C)
#define MIX_ALPHA_CTRL(n, m)            (DISP_PROC(n) + 0x010 + (m) * 4)
#define OUT_TIMING_CTRL(n)              (DISP_PROC(n) + 0x100)
#define OUT_TIMING_INT(n)               (DISP_PROC(n) + 0x104)
#define OUT_TIMING_INT_STATUS(n)        (DISP_PROC(n) + 0x108)
#define OUT_TIMING_LINE_SET(n)          (DISP_PROC(n) + 0x10C)
#define OUT_TIMING_ACTIVE_SIZE(n)       (DISP_PROC(n) + 0x110)
#define OUT_TIMING_H_PORCH(n)           (DISP_PROC(n) + 0x114)
#define OUT_TIMING_V_PORCH(n)           (DISP_PROC(n) + 0x118)
#define OUT_TIMING_SYNC_PLUSE(n)        (DISP_PROC(n) + 0x11C)
#define OUT_TIMING_POL_SET(n)           (DISP_PROC(n) + 0x120)
#define OUT_TIMING_FSYNC(n)             (DISP_PROC(n) + 0x124)
#define OUT_TIMING_START_DELAY(n)       (DISP_PROC(n) + 0x128)
#define OUT_TIMING_DEBUG(n)             (DISP_PROC(n) + 0x12C)
#define CONFIG_UPDATE(n)                (DISP_PROC(n) + 0x130)
#define COLOR_BAR_CTRL(n)               (DISP_PROC(n) + 0x134)
#define OUT_DEBUG_COLOR(n)              (DISP_PROC(n) + 0x138)
#define CRC_CTRL(n)                     (DISP_PROC(n) + 0x140)
#define CRC_CHECK(n)                    (DISP_PROC(n) + 0x144)
#define CRC_INPUT_ID(n)                 (DISP_PROC(n) + 0x148)
#define CRC_OUTPUT_ID(n)                (DISP_PROC(n) + 0x14C)
#define POST_CTRL(n)                    (DISP_PROC(n) + 0x200)
#define DITHER_RAND_SEED(n)             (DISP_PROC(n) + 0x204)
#define DITHER_RAND_MASK_BITS(n)        (DISP_PROC(n) + 0x208)
#define OUTPUT_COLOR_DEPTH(n)           (DISP_PROC(n) + 0x20C)
#define CCM_C00(n)                      (DISP_PROC(n) + 0x210)
#define CCM_C01(n)                      (DISP_PROC(n) + 0x214)
#define CCM_C02(n)                      (DISP_PROC(n) + 0x218)
#define CCM_OFFSET0(n)                  (DISP_PROC(n) + 0x21C)
#define CCM_C10(n)                      (DISP_PROC(n) + 0x220)
#define CCM_C11(n)                      (DISP_PROC(n) + 0x224)
#define CCM_C12(n)                      (DISP_PROC(n) + 0x228)
#define CCM_OFFSET1(n)                  (DISP_PROC(n) + 0x22C)
#define CCM_C20(n)                      (DISP_PROC(n) + 0x230)
#define CCM_C21(n)                      (DISP_PROC(n) + 0x234)
#define CCM_C22(n)                      (DISP_PROC(n) + 0x238)
#define CCM_OFFSET2(n)                  (DISP_PROC(n) + 0x23C)

/* m = 0:15 */
#define GAMMA_RED_LUT(n, m)             (DISP_PROC(n) + 0x240 + 4 * (m))
#define GAMMA_GREEN_LUT(n, m)           (DISP_PROC(n) + 0x280 + 4 * (m))
#define GAMMA_BLUE_LUT(n, m)            (DISP_PROC(n) + 0x2C0 + 4 * (m))

#define DE_CTRL_EN                      BIT(0)
#define DE_DISPLAY_MODE(x)              (((x) & 0x3) << 8)
#define DE_DISPLAY_MODE_MASK            GENMASK(9, 8)
#define DE_PORT_TIMING_EN               BIT(12)

#define CQ_RDY(x)                       (((x) & 0x1U) << 31)
#define CMDQ_HEAD_LEN(x)                (((x) & 0xffff))

#define POTR_LAYER_SEL_SET(x)           ((0x1) << (x))
#define WB_MODE(x)                      (((x) & 0x1) << 24)
#define WB_CSC_COLOR_SPACE(x)           (((x) & 0x3) << 17)
#define WB_CSC_EN(x)                    (((x) & 0x1) << 16)
#define WB_CSC_FORMAT(x)                (((x) & 0x3f) << 8)
#define WB_DISP_SELECT(x)               (((x) & 0x3) << 4)
#define WB_PATH_SELECT(x)               (((x) & 0x3) << 2)
#define WB_EN(x)                        (((x) & 0x1) << 0)

#define WB_OVERFLOW_INT                 BIT(2)
#define WB_FRAME_DONE_INT               BIT(1)
#define WB_FINISH_INT                   BIT(0)

#define DE_INIT_DONE_STATUS             BIT(31)
#define DE_CLOSE_STATUS                 BIT(30)
#define WB_OVERFLOW_STATUS              BIT(2)
#define WB_FRAME_DONE_STATUS            BIT(1)
#define WB_FINISH_STATUS                BIT(0)

#define WB_OFFSET_SET(y, x)             ((((y) & 0x1fff) << 16) \
					| (((x) & 0x1fff) << 0))

#define WB_STRIDE_SET(p0, p1)           ((((p1) & 0x1fff) << 16) \
					| (((p0) & 0x1fff) << 0))

#define WB_HIGH_ADDR_SET(p0, p1)        ((((p1) & 0xff) << 8) \
					| (((p0) & 0xff) << 0))

#define WB_SCALER_CTRL_EN(x)            (((x) & 0x1) << 0)

#define WB_INPUT_SIZE_SET(w, h)         (((((h) - 1) & 0x1fff) << 16) \
					| ((((w) - 1) & 0x1fff) << 0))

#define WB_OUTPUT_SIZE_SET(w, h)        (((((h) - 1) & 0x1fff) << 16) \
					| ((((w) - 1) & 0x1fff) << 0))

#define WB_H_INIT_PHASE_SET(x)          ((x) & 0xfffff)
#define WB_H_RATIO_SET(x)               ((x) & 0x1fffff)
#define WB_V_INIT_PHASE_SET(x)          ((x) & 0xfffff)
#define WB_V_RATIO_SET(x)               ((x) & 0x1fffff)
#define DE_VERSION(x)                   ((x) & 0xffff)

#define LAYER_G_ALPHA(x)                (((x) & 0xff) << 24)
#define LAYER_ALPHA_MODE(x)             (((x) & 0x3) << 22)
#define LAYER_ALPHA_INVERSE(x)          (((x) & 0x1) << 21)
#define LAYER_PRE_MUL_EN(x)             (((x) & 0x1) << 20)
#define LAYER_COLOR_SPACE(x)            (((x) & 0x3) << 17)
#define LAYER_CSC_EN(x)                 (((x) & 0x1) << 16)
#define LAYER_FORMAT(x)                 (((x) & 0x3f) << 8)
#define LAYER_ALPHA_EN(x)               (((x) & 0x1) << 2)
#define LAYER_COLOR_KEY_EN(x)           (((x) & 0x1) << 1)
#define LAYER_EN(x)                     (((x) & 0x1) << 0)

#define LAYER_CTRL_FORMAT_MASK          GENMASK(14, 8)

#define LAYER_SIZE_SET(w, h)            (((((h) - 1) & 0x1fff) << 16) \
					| ((((w) - 1) & 0x1fff) << 0))

#define LAYER_BG_COLOR_SET(r, g, b)     ((((r) & 0xff) << 16) | (((g) & 0xff) << 8) \
					| (((b) & 0xff) << 0))

#define LAYER_COLOR_KEY(r, g, b)        ((((r) & 0xff) << 16) | (((g) & 0xff) << 8) \
					| (((b) & 0xff) << 0))


#define LAYER_OFFSET_SET(x, y)          ((((y) & 0x1fff) << 16) \
					| (((x) & 0x1fff) << 0))

#define LAYER_RECT_Z_ORDDER_SET(i, x)   (((x) & 0xf) << ((i * 4) + 16))

#define LAYER_RECT_Z_ORDDER_SET_MASK(i)   (0xf << ((i * 4) + 16))

#define LAYER_RECT_EN(x, r)             (((x) & 0x1) << (r))


#define LAYER_RECT_SIZE_SET(w, h)       (((((h) - 1) & 0x1fff) << 16) \
					| ((((w) - 1) & 0x1fff) << 0))

#define LAYER_RECT_OFFSET_SET(x, y)     ((((y) & 0x1fff) << 16) \
					| (((x) & 0x1fff) << 0))

#define LAYER_RECT_STRIDE_SET(x, y)     ((((y) & 0xffff) << 16) \
					| (((x) & 0xffff) << 0))

#define LAYER_RECT_G_ALPHA(x)           (((x) & 0xffU) << 24)

#define LAYER_RECT_ALPHA_MODE(x)        (((x) & 0x3) << 22)

#define LAYER_RECT_P_MUL_EN(x)          (((x) & 0x1) << 20)

#define LAYER_RECT_P_MUL_MODE(x)        (((x) & 0x1) << 3)


#define LAYER_HIGH_ADDR(p0, p1, p2)     ((((p2) & 0xff) << 16) \
					| (((p1) & 0xff) << 8) \
					| (((p0) & 0xff) << 0))

#define LAYER_CSC_COEF0_SET(x, y)       ((((y) & 0x3fff) << 16) \
					| (((x) & 0x3fff) << 0))

#define LAYER_CSC_COEF1_SET(x, y)       ((((y) & 0x3fff) << 16) \
					| (((x) & 0x3fff) << 0))

#define LAYER_CSC_COEF2_SET(x, y)       ((((y) & 0x3fff) << 16) \
					| (((x) & 0x3fff) << 0))

#define LAYER_CSC_COEF3_SET(x, y)       ((((y) & 0x3fff) << 16) \
					| (((x) & 0x3fff) << 0))

#define LAYER_CSC_COEF4_SET(x, y)       ((((y) & 0x1ff) << 16) \
					| (((x) & 0x3fff) << 0))

#define LAYER_CSC_COEF5_SET(x, y)       ((((y) & 0x1ff) << 16) \
					| (((x) & 0x1ff) << 0))

#define SCALER_METHOD_SET(x)            (((x) & 0x3) << 1)
#define SCALER_CTRL_EN(x)               (((x) & 0x1) << 0)

#define SCALER_OUTPUT_SIZE_SET(w, h)    (((((h) - 1) & 0x1fff) << 16) \
					| ((((w) - 1) & 0x1fff) << 0))

#define SCALER_PHASE_SET(x)             ((x) & 0xfffff)
#define SCALER_RATIO_SET(x)             ((x) & 0x1fffff)

#define SHARP_CTRL_SET(x0, x1, x2, x3, x4, x5) ((((x5) & 0x1) << 20) | (((x4) & 0x1) << 16) \
					| (((x3) & 0x1) << 12) | (((x2) & 0x3) << 8) \
					| (((x1) & 0x1) << 4) | (((x0) & 0x1) << 0))
#define SHARP_SHOOT_SET(x0, x1, x2)     ((((x2) & 0xffff) << 16) | (((x1) & 0x3f) << 8) \
					| (((x0) & 0x3f) << 0))
#define SHARP_COR_GAIN_SET(x0, x1, x2, x3) ((((x3) & 0xff) << 24) | (((x2) & 0xff) << 16) \
					| (((x1) & 0xff) << 8) | (((x0) & 0xff) << 0))
#define SHARP_VAR_MEAN_SET(x0)          (((x0) & 0xffff) << 0)
#define SHARP_SUM_LOW_SET(x0)           (((x0) & 0xffffffff) << 0)
#define SHARP_SUM_HIGH_SET(x0)          (((x0) & 0xff) << 0)

#define DCI_CTRL_SET(x0, x1, x2, x3)    ((((x3) & 0x1) << 8) | (((x2) & 0x1) << 4) \
					| (((x1) & 0x1) << 1) | (((x0) & 0x1) << 0))
#define DCI_GLOBAL_MEAN_SET(x0, x1)     ((((x1) & 0xfffff) << 12) | (((x0) & 0xff) << 0))
#define DCI_SKIN_SET(x0, x1, x2, x3)    ((((x3) & 0xff) << 24) | (((x2) & 0xff) << 16) \
					| (((x1) & 0xff) << 8) | (((x0) & 0xff) << 0))
#define DCI_DIVISOR_SET(x0, x1)         ((((x1) & 0x3fff) << 16) | (((x0) & 0x3fff) << 0))
#define DCI_HIST_LOW_ADDR_SET(x)        (((x) & 0xffffffff) << 0)
#define DCI_HIST_HIGH_ADDR_SET(x)       (((x) & 0x3fff) << 0)
#define DCI_REGION_HUE_MEAN_SET(x0, x1) ((((x1) & 0xfff) << 16) | (((x0) & 0xfff) << 0))
#define DCI_GLOBAL_SUM_SET(x)           (((x) & 0xffffffff) << 0)
#define DCI_GLOBAL_DIFF_SUM_LOW_SET(x)  (((x) & 0xffffffff) << 0)
#define DCI_GLOBAL_DIFF_SUM_HIGH_SET(x0, x1, x2, x3, x4, x5, x6, x7, x8)     ( \
					(((x8) & 0x1) << 23) | (((x7) & 0x1) << 22) \
					| (((x6) & 0x1) << 21) | (((x5) & 0x1) << 20) \
					| (((x4) & 0x1) << 19) | (((x3) & 0x1) << 18) \
					| (((x2) & 0x1) << 17) | (((x1) & 0x1) << 16) \
					| (((x0) & 0xff) << 0))
#define DCI_REGION_HUE_DIFF_SUM_HIGH_SET(x0, x1, x2, x3, x4, x5, x6, x7)     ( \
					(((x7) & 0xf) << 28) | (((x6) & 0xf) << 24) \
					| (((x5) & 0xf) << 20) | (((x4) & 0xf) << 16) \
					| (((x3) & 0xf) << 12) | (((x2) & 0xf) << 8) \
					| (((x1) & 0xf) << 4) | (((x0) & 0xf) << 0))
#define DCI_REGION_HUE_SUM_SET(x)       (((x) & 0xffffffff) << 0)
#define DCI_LUT_SET(x0, x1, x2, x3)     ((((x3) & 0xff) << 24) | (((x2) & 0xff) << 16) \
					| (((x1) & 0xff) << 8) | (((x0) & 0xff) << 0))

#define CM_HUE_SET(x0, x1)              ((((x1) & 0xfff) << 16) | (((x0) & 0xfff) << 0))
#define CM_SAT_SET(x0, x1)              ((((x1) & 0x3ff) << 16) | (((x0) & 0x3ff) << 0))
#define CM_VAL_SET(x0, x1, x2, x3)      ((((x3) & 0xff) << 24) | (((x2) & 0xff) << 16) \
					| (((x1) & 0xff) << 8) | (((x0) & 0xff) << 0))
#define CM_HGAIN_SET(x0, x1, x2)        ((((x2) & 0x1ff) << 23) | (((x1) & 0x7ff) << 12) \
					| (((x0) & 0x7ff) << 0))
#define CM_SVGAIN_SET(x0, x1, x2)       ((((x2) & 0xff) << 16) | (((x1) & 0xff) << 8) \
					| (((x0) & 0xff) << 0))

#define COMP_DE_P_MUL(x)                (((x) & 0x1) << 23)
#define COMP_BG_BLEND_EN(x)             (((x) & 0x1) << 0)
#define COMP_LAYER_Z_ORDDER_SET(i, x)   (((x) & 0xf) << ((i) * 4))
#define COMP_LAYER_Z_ORDDER_SET_MASK(i)	(0xf << ((i) * 4))
#define COMP_LAYER_Z_ORDDER_GET(i, v)	(((v) >> ((i) * 4)) & 0xf)

#define COMP_BG_COLOR_SET(r, g, b)      ((((r) & 0xf) << 16) | (((g) & 0xf) << 8) \
					| (((b) & 0xf) << 0))
#define COMP_OUTPUT_SIZE_SET(w, h)      (((((h) - 1) & 0x1fff) << 16) \
					| ((((w) - 1) & 0x1fff) << 0))

#define COMP_MIX_DST_FACTOR_MODE(x)     (((x) & 0x7) << 16)
#define COMP_MIX_SRC_FACTOR_MODE(x)     (((x) & 0x7) << 0)

#define TIMING_FILED_VTOTAL_PARITY(x)   (((x) & 0x1) << 26)
#define TIMING_FILED_SEQ(x)             (((x) & 0x1) << 25)
#define TIMING_FILED_MODE(x)            (((x) & 0x1) << 24)
#define TIMING_TE_PULSE_WIDTH(x)        (((x) & 0xffff) << 8)
#define TIMING_DE_MODE(x)               (((x) & 0x3) << 4)
#define TIMING_CSC_COLOR_SPACE(x)       (((x) & 0x3) << 2)
#define TIMING_CSC_EN(x)                (((x) & 0x1) << 1)
#define TIMING_EN                       BIT(0)

#define TIMING_SF_END_INT               BIT(8)
#define CMDQ_ERROR_INT                  BIT(5)
#define CMDQ_FINISH_INT                 BIT(4)
#define TIMING_INIT_DCI_DONE            BIT(3)
#define TIMING_INIT_UNDERFLOW           BIT(2)
#define TIMING_INIT_LINE                BIT(1)
#define TIMING_INIT_V_BLANK             BIT(0)

#define TIMING_SF_END_FLAG              BIT(8)
#define CMDQ_ERROR_FLAG                 BIT(5)
#define CMDQ_FINISH_FLAG                BIT(4)
#define TIMING_INIT_UNDERFLOW_FLAG      BIT(2)
#define TIMING_INIT_LINE_FLAG           BIT(1)
#define TIMING_INIT_V_BLANK_FLAG        BIT(0)

#define TIMING_LINE_SET_PREFETCH_LINE(x)      (((x) & 0x1fff) << 16)
#define TIMING_LINE_SET_INT_LINE(x)           (((x) & 0x1fff))
#define TIMING_LINE_SET_INT_LINE_MASK         GENMASK(12, 0)

#define TIMING_ACTIVE_SIZE_SET(w, h)          (((((h) - 1) & 0x1fff) << 16) \
					      | ((((w) - 1) & 0x1fff) << 0))
#define TIMING_H_PORCH_SET(f, b)              ((((b) & 0x1fff) << 16) | (((f) & 0x1fff) << 0))
#define TIMING_V_PORCH_SET(f, b)              ((((b) & 0x1fff) << 16) | (((f) & 0x1fff) << 0))
#define TIMING_SYNC_PLUSE_SET_H_V(h, v)       ((((v) & 0x7ff) << 16) | (((h) & 0x7ff) << 0))
#define TIMING_POL_SET_H_V(h, v)              ((((v) & 0x1) << 1) | (((h) & 0x1) << 0))

#define TIMING_F_SYNC_EN(x)                   (((x) & 0x1) << 31)
#define TIMING_F_SYNC_POL(x)                  (((x) & 0x1) << 30)
#define TIMING_F_SYNC_LINE_NUM(x)             (((x) & 0x1fff) << 16)
#define TIMING_FSYNC_WIDTH(x)                 (((x) & 0x1fff) << 0)

#define TIMING_START_DELAY_LINE(x)            (((x) & 0x1fff) << 0)

#define DE_CONFIG_UPDATE_EN                   BIT(0)

#define COLOR_BAR_MODE(x)                     (((x) & 0x7) << 8)
#define COLOR_DEBUG_MODE(x)                   (((x) & 0x3) << 0)

#define CRC_EN(x)                             (((x) & 0x1) << 31)
#define POST_CSC_COLOR_SPACE_MASK             GENMASK(6, 5)
#define POST_CSC_COLOR_SPACE(x)               (((x) & 0x3) << 5)
#define POST_CSC_EN(x)                        (((x) & 0x1) << 4)
#define POST_GAMMA_EN(x)                      (((x) & 0x1) << 2)
#define POST_CCM_EN(x)                        (((x) & 0x1) << 1)
#define POST_DITHER_EN(x)                     (((x) & 0x1) << 0)

#define RAND_DITHER_EN(x)                     (((x) & 0x1) << 31)
#define RAND_TEMPORAL_DITHER_EN(x)            (((x) & 0x1) << 27)
#define RAND_DITHER_SEED_SET(x)               (((x) & 0xffffff))
#define RAND_DITHER_RAND_MASK_SET(x)          (((x) & 0xffffff))
#define OUTPUT_COLOR_DEPTH_SET(r, g, b)       ((((r) & 0x3) << 16) | (((g) & 0x3) << 8) \
					      | ((b) & 0x3))

#define CCM_COEF_SET0(x)                      (((x) & 0xfff))
#define CCM_COEF_SET1(x)                      (((x) & 0x1ff))

void artinchip_crtc_timing_enable(struct disp_port *dp, u32 enable);
int artinchip_crtc_splash_handover(struct drm_crtc *crtc,
				   struct drm_display_mode *mode);

#endif /* _ARTINCHIP_CRTC_H_ */
