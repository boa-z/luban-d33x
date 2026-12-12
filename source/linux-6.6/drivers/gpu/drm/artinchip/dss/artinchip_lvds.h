/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 * Authors:  Huahui <huahui.mai@artinchip.com>
 */

#ifndef _ARTINCHIP_LVDS_
#define _ARTINCHIP_LVDS_

#include <linux/bits.h>
#include <linux/io.h>
#include <linux/types.h>

enum lvds_mode {
	LVDS_VESA_24  = 0x0,
	LVDS_JEIDA_24 = 0x1,
	LVDS_JEIDA_18 = 0x2
};

enum lvds_link_mode {
	LVDS_SINGLE_LINK0  = 0x0,
	LVDS_SINGLE_LINK1  = 0x1,
	LVDS_DOUBLE_SCREEN = 0x2,
	LVDS_DUAL_LINK     = 0x3
};

#define LVDS_CTL_MODE_MASK		GENMASK(9, 8)
#define LVDS_CTL_MODE(x)		(((x) & 0x3) << 8)
#define LVDS_CTL_LINK_MASK		GENMASK(5, 4)
#define LVDS_CTL_LINK(x)		(((x) & 0x3) << 4)

#define LVDS_CTL_LINK_SWAP_EN		BIT(2)
#define LVDS_CTL_SYNC_MODE_EN		BIT(1)
#define LVDS_CTL_EN			BIT(0)

#define LVDS_SWAP_D3_SEL_MASK		GENMASK(18, 16)
#define LVDS_SWAP_D3_SEL(x)		(((x) & 0x7) << 16)

#define LVDS_SWAP_CK_SEL_MASK		GENMASK(14, 12)
#define LVDS_SWAP_CK_SEL(x)		(((x) & 0x7) << 12)

#define LVDS_SWAP_D2_SEL_MASK		GENMASK(10, 8)
#define LVDS_SWAP_D2_SEL(x)		(((x) & 0x7) << 8)

#define LVDS_SWAP_D1_SEL_MASK		GENMASK(6, 4)
#define LVDS_SWAP_D1_SEL(x)		(((x) & 0x7) << 4)

#define LVDS_SWAP_D0_SEL_MASK		GENMASK(2, 0)
#define LVDS_SWAP_D0_SEL(x)		(((x) & 0x7) << 0)

#define LVDS_POL_D3_INVERSE		BIT(4)
#define LVDS_POL_CK_INVERSE		BIT(3)
#define LVDS_POL_D2_INVERSE		BIT(2)
#define LVDS_POL_D1_INVERSE		BIT(1)
#define LVDS_POL_D0_INVERSE		BIT(0)

#define LVDS_PHY_D3_EN			BIT(16)
#define LVDS_PHY_CK_EN			BIT(15)
#define LVDS_PHY_D2_EN			BIT(14)
#define LVDS_PHY_D1_EN			BIT(13)
#define LVDS_PHY_D0_EN			BIT(12)

#define LVDS_PHY_EN_MB			BIT(7)
#define LVDS_PHY_EN_LDO			BIT(6)

/* common mode voltage */
#define LVDS_COMMON_MODE_VOLT_MASK	GENMASK(5, 4)
#define LVDS_COMMON_MODE_VOLT(x)	(((x) & 0x3) << 4)

#define LVDS_WAVEFORM_SLOPE_MASK	GENMASK(3, 2)
#define LVDS_WAVEFORM_SLOPE(x)		(((x) & 0x3) << 2)

/* differential mode voltage */
#define LVDS_DIFF_MODE_VOLT_MASK	GENMASK(1, 0)
#define LVDS_DIFF_MODE_VOLT(x)		(((x) & 0x3) << 0)

#define LVDS_PHYS_BASE			0x18000000
#define LVDS_PHYS_CTL			0x440
#define LVDS_PHY0_SEL			BIT(0)
#define LVDS_PHY1_SEL			BIT(16)

#define LVDS_CTL			0x00
#define LVDS_CK_CFG			0x10
#define LVDS_0_LANES			0x20
#define LVDS_1_LANES			0x24
#define LVDS_0_POL_CTL			0x28
#define LVDS_1_POL_CTL			0x2C
#define LVDS_0_PHY_CTL			0x30
#define LVDS_1_PHY_CTL			0x34
#define LVDS_VERSION			0xFC

#endif /* _ARTINCHIP_LVDS_ */
