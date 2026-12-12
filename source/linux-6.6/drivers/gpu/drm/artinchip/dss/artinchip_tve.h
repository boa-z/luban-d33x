/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Copyright (C) 2025-2026 ArtInChip Technology Co., Ltd.
 * Authors:  ArtInChip
 */

#ifndef _ARTINCHIP_TVE_H_
#define _ARTINCHIP_TVE_H_

#include <linux/bits.h>
#include <linux/io.h>
#include <linux/types.h>

#define DISCONN_SECOND_EN	0x3
#define DISCONN_FIRST_EN	0x2
#define CONNECT_SECOND_EN	0x1
#define CONNECT_FIRST_EN	0x0

#define DISCONN_SECOND_STAT	0x3
#define DISCONN_FIRST_STAT	0x2
#define CONNECT_SECOND_STAT	0x1
#define CONNECT_FIRST_STAT	0x0

#define TVE_SYNC	0x0
#define TVE_Y		0x1
#define TVE_UV		0x2
#define TVE_Cb		0x3
#define TVE_Cr		0x4

#define DCT_START	0x0
#define DCT_CHANGE	0x1
#define DCT_END		0x2
#define DCT_VALUE	0x3

enum tve_mode {
	TVE_NTSC_M	= 0x0,
	TVE_PAL		= 0x1,
	TVE_NTSC_960H	= 0x2,
	TVE_PAL_960H	= 0x3,
	TVE_720P_25	= 0x12,
	TVE_720P_30	= 0x14,
	TVE_720P_50	= 0x15,
	TVE_720P_59	= 0x16,
	TVE_720P_60	= 0x17,
	TVE_1080P_24	= 0x19,
	TVE_1080P_25	= 0x1A,
	TVE_1080P_29	= 0x1B,
	TVE_1080P_30	= 0x1C,
	TVE_960P_30	= 0x23,
	TVE_1440P_25	= 0x60,
	TVE_1440P_30	= 0x61,
	TVE_1980P_12_5	= 0x62,
	TVE_1980P_20	= 0x63,
	TVE_2160P_15	= 0x64
};

enum tve_format {
	NTSC_PAL	= 0x0,
	HD_A		= 0x4,
	HD_C		= 0x5,
	HD_T		= 0x6
};

/* The following registers support automatic loading */
#define TVE_CTL1_MODE_MASK		GENMASK(6, 0)
#define TVE_CTL1_MODE(x)		(((x) & 0x07F) << 0)
#define TVE_CTL1_BIST			BIT(7)
#define TVE_CTL2_AUTO_EN		BIT(7)
#define TVE_CTL2_FORMAT_MASK		GENMASK(2, 0)
#define TVE_CTL2_FORMAT(x)		(((x) & 0x7) << 0)

#define TVE_INT_DISCONN2_EN		BIT(3)
#define TVE_INT_DISCONN1_EN		BIT(2)
#define TVE_INT_CONN2_EN		BIT(1)
#define TVE_INT_CONN1_EN		BIT(0)

#define TVE_INT_DISCONN2_STAT		BIT(3)
#define TVE_INT_DISCONN1_STAT		BIT(2)
#define TVE_INT_CONN2_STAT		BIT(1)
#define TVE_INT_CONN1_STAT		BIT(0)

#define TVE_SYNC_SCALING_MASK		GENMASK(7, 0)
#define TVE_SYNC_SCALING(x)		(((x) & 0x0FF) << 0)
#define TVE_Y_SCALING_MASK		GENMASK(7, 0)
#define TVE_Y_SCALING(x)		(((x) & 0x0FF) << 0)
#define TVE_UV_SCALING_MASK		GENMASK(7, 0)
#define TVE_UV_SCALING(x)		(((x) & 0x0FF) << 0)
#define TVE_Cb_SCALING_MASK		GENMASK(7, 0)
#define TVE_Cb_SCALING(x)		(((x) & 0x0FF) << 0)
#define TVE_Cr_SCALING_MASK		GENMASK(7, 0)
#define TVE_Cr_SCALING(x)		(((x) & 0x0FF) << 0)

#define TVE_H_PHASE_MASK		GENMASK(12, 0)
#define TVE_H_PHASE(x)			(((x) & 0x1FFF) << 0)
#define TVE_H_BLANK_START_MASK		GENMASK(12, 0)
#define TVE_H_BLANK_START(x)		(((x) & 0x1FFF) << 0)
#define TVE_H_BLANK_END_MASK		GENMASK(12, 0)
#define TVE_H_BLANK_END(x)		(((x) & 0x1FFF) << 0)
#define TVE_H_SYNC_START_MASK		GENMASK(12, 0)
#define TVE_H_SYNC_START(x)		(((x) & 0x1FFF) << 0)
#define TVE_H_BROAD1_START_MASK		GENMASK(12, 0)
#define TVE_H_BROAD1_START(x)		(((x) & 0x1FFF) << 0)
#define TVE_H_BROAD1_WIDTH_MASK		GENMASK(12, 0)
#define TVE_H_BROAD1_WIDTH(x)		(((x) & 0x1FFF) << 0)
#define TVE_H_BROAD2_START_MASK		GENMASK(12, 0)
#define TVE_H_BROAD2_START(x)		(((x) & 0x1FFF) << 0)
#define TVE_H_BROAD2_WIDTH_MASK		GENMASK(12, 0)
#define TVE_H_BROAD2_WIDTH(x)		(((x) & 0x1FFF) << 0)
#define TVE_H_SYNC_END_MASK		GENMASK(12, 0)
#define TVE_H_SYNC_END(x)		(((x) & 0x1FFF) << 0)

#define TVE_BURST_AMP_MASK		GENMASK(7, 0)
#define TVE_BURST_AMP(x)		(((x) & 0x0FF) << 0)
#define TVE_BURST_GATE_START_MASK	GENMASK(12, 0)
#define TVE_BURST_GATE_START(x)		(((x) & 0x1FFF) << 0)
#define TVE_BURST_GATE_END_MASK		GENMASK(12, 0)
#define TVE_BURST_GATE_END(x)		(((x) & 0x1FFF) << 0)
#define TVE_BURST_REST_START_MASK	GENMASK(12, 0)
#define TVE_BURST_REST_START(x)		(((x) & 0x1FFF) << 0)
#define TVE_BURST_REST_END_MASK		GENMASK(12, 0)
#define TVE_BURST_REST_END(x)		(((x) & 0x1FFF) << 0)

#define TVE_HALFLINE_START_MASK		GENMASK(12, 0)
#define TVE_HALFLINE_START(x)		(((x) & 0x1FFF) << 0)

#define TVE_EQUALIZING1_END_MASK	GENMASK(12, 0)
#define TVE_EQUALIZING1_END(x)		(((x) & 0x1FFF) << 0)
#define TVE_EQUALIZING2_END_MASK	GENMASK(12, 0)
#define TVE_EQUALIZING2_END(x)		(((x) & 0x1FFF) << 0)

#define TVE_V_PHASE_MASK		GENMASK(11, 0)
#define TVE_V_PHASE(x)			(((x) & 0x0FFF) << 0)
#define TVE_V_SYNC1_START_MASK		GENMASK(11, 0)
#define TVE_V_SYNC1_START(x)		(((x) & 0x0FFF) << 0)
#define TVE_V_SYNC1_END_MASK		GENMASK(11, 0)
#define TVE_V_SYNC1_END(x)		(((x) & 0x0FFF) << 0)
#define TVE_V_SYNC2_START_MASK		GENMASK(11, 0)
#define TVE_V_SYNC2_START(x)		(((x) & 0x0FFF) << 0)
#define TVE_V_SYNC2_END_MASK		GENMASK(11, 0)
#define TVE_V_SYNC2_END(x)		(((x) & 0x0FFF) << 0)
#define TVE_V_BLANK1_START_MASK		GENMASK(11, 0)
#define TVE_V_BLANK1_START(x)		(((x) & 0x0FFF) << 0)
#define TVE_V_BLANK1_END_MASK		GENMASK(11, 0)
#define TVE_V_BLANK1_END(x)		(((x) & 0x0FFF) << 0)
#define TVE_V_BLANK2_START_MASK		GENMASK(11, 0)
#define TVE_V_BLANK2_START(x)		(((x) & 0x0FFF) << 0)
#define TVE_V_BLANK2_END_MASK		GENMASK(11, 0)
#define TVE_V_BLANK2_END(x)		(((x) & 0x0FFF) << 0)

#define TVE_FSC_SEED_MASK		GENMASK(31, 0)
#define TVE_FSC_SEED(x)			(((x) & 0xFFFFFFFF) << 0)

#define TVE_NTSC_HUE_MASK		GENMASK(9, 0)
#define TVE_NTSC_HUE(x)			(((x) & 0x03FF) << 0)

#define TVE_DCT_START_MASK		GENMASK(11, 0)
#define TVE_DCT_START(x)		(((x) & 0x0FFF) << 0)
#define TVE_DCT_CHANGE_MASK		GENMASK(11, 0)
#define TVE_DCT_CHANGE(x)		(((x) & 0x0FFF) << 0)
#define TVE_DCT_END_MASK		GENMASK(11, 0)
#define TVE_DCT_END(x)			(((x) & 0x0FFF) << 0)
#define TVE_DCT_VALUE_MASK		GENMASK(11, 0)
#define TVE_DCT_VALUE(x)		(((x) & 0x0FFF) << 0)

#define  TVE_CTL1			0x000
#define  TVE_CTL2			0x010
#define  TVE_INT_EN			0x020
#define  TVE_INT_STA			0x030
#define  TVE_SCALING_BASE		0x040
#define  TVE_BURST_BASE			0x050
#define  TVE_HORIZONTAL_BASE		0x100
#define  TVE_HALFLINE			0x280
#define  TVE_EQUALIZING1		0x2A0
#define  TVE_EQUALIZING2		0x2C0
#define  TVE_VERTICAL_BASE		0x400
#define  TVE_FSC			0x600
#define  TVE_NTSC			0x680
#define  TVE_DCT_BASE			0xB80
#define  TVE_ANA_CTRL			0xC00
#define  TVE_VERSION			0xFFC

/* scaling */
#define  TVE_SYNC_SCALING_ADDR		(TVE_SCALING_BASE + 0x000)
#define  TVE_Y_SCALING_ADDR		(TVE_SCALING_BASE + 0x020)
#define  TVE_UV_SCALING_ADDR		(TVE_SCALING_BASE + 0x030)
#define  TVE_Cb_SCALING_ADDR		(TVE_SCALING_BASE + 0x040)
#define  TVE_Cr_SCALING_ADDR		(TVE_SCALING_BASE + 0x050)

/* TVE Horizontal Phase*/
#define  TVE_H_PHASE_ADDR		(TVE_HORIZONTAL_BASE + 0x000)
#define  TVE_H_BLANK_START_ADDR		(TVE_HORIZONTAL_BASE + 0x020)
#define  TVE_H_BLANK_END_ADDR		(TVE_HORIZONTAL_BASE + 0x040)
#define  TVE_H_SYNC_START_ADDR		(TVE_HORIZONTAL_BASE + 0x060)
#define  TVE_H_BROAD1_START_ADDR	(TVE_HORIZONTAL_BASE + 0x080)
#define  TVE_H_BROAD1_WIDTH_ADDR	(TVE_HORIZONTAL_BASE + 0x0A0)
#define  TVE_H_BROAD2_START_ADDR	(TVE_HORIZONTAL_BASE + 0x140)
#define  TVE_H_BROAD2_WIDTH_ADDR	(TVE_HORIZONTAL_BASE + 0x160)
#define  TVE_H_SYNC_END_ADDR		(TVE_HORIZONTAL_BASE + 0x120)

/* TVE Burst */
#define  TVE_BURST_AMP_ADDR		(TVE_BURST_BASE + 0x000)
#define  TVE_BURST_GATE_START_ADDR	(TVE_BURST_BASE + 0x170)
#define  TVE_BURST_GATE_END_ADDR	(TVE_BURST_BASE + 0x290)
#define  TVE_BURST_REST_START_ADDR	(TVE_BURST_BASE + 0x190)
#define  TVE_BURST_REST_END_ADDR	(TVE_BURST_BASE + 0x1B0)

/* TVE Vertical Phase*/
#define  TVE_V_PHASE_ADDR		(TVE_VERTICAL_BASE + 0x000)
#define  TVE_V_BLANK1_START_ADDR	(TVE_VERTICAL_BASE + 0x020)
#define  TVE_V_BLANK1_END_ADDR		(TVE_VERTICAL_BASE + 0x040)
#define  TVE_V_SYNC1_START_ADDR		(TVE_VERTICAL_BASE + 0x060)
#define  TVE_V_SYNC1_END_ADDR		(TVE_VERTICAL_BASE + 0x080)
#define  TVE_V_SYNC2_START_ADDR		(TVE_VERTICAL_BASE + 0x0A0)
#define  TVE_V_SYNC2_END_ADDR		(TVE_VERTICAL_BASE + 0x0C0)
#define  TVE_V_BLANK2_START_ADDR	(TVE_VERTICAL_BASE + 0x0E0)
#define  TVE_V_BLANK2_END_ADDR		(TVE_VERTICAL_BASE + 0x100)

/* TVE DCT */
#define  TVE_DCT_START_ADDR		(TVE_DCT_BASE + 0x000)
#define  TVE_DCT_CHANGE_ADDR		(TVE_DCT_BASE + 0x010)
#define  TVE_DCT_END_ADDR		(TVE_DCT_BASE + 0x020)
#define  TVE_DCT_VALUE_ADDR		(TVE_DCT_BASE + 0x030)

#endif /* _ARTINCHIP_TVE_ */
