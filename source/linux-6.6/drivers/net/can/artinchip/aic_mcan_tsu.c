// SPDX-License-Identifier: GPL-2.0-only
/*
 * Drivers for the extension-module TSU of M_CAN controller in ArtInChip SoC
 *
 * Copyright (C) 2025 ArtInChip Technology Co., Ltd.
 * Authors:  Deqiang Lin <deqiang.lin@artinchip.com>
 */

#include <linux/types.h>
#include <linux/bits.h>

#include "aic_mcan.h"
#include "aic_mcan_tsu.h"

enum m_can_tsu_reg {
	TSU_CREL  =     (0x00000160UL),  // Core Release Register, V0.9.0 from 23.05.2018
	TSU_TSCFG =     (0x00000164UL),  // Timestamp Configuration
	TSU_TSS1  =     (0x00000168UL),  // Timestamp Status 1
	TSU_TSS2  =     (0x0000016CUL),  // Timestamp Status 2
	TSU_TS0   =     (0x00000170UL),  // Timestamp 0
	TSU_TS1   =     (0x00000174UL),  // Timestamp 1
	TSU_TS2   =     (0x00000178UL),  // Timestamp 2
	TSU_TS3   =     (0x0000017CUL),  // Timestamp 3
	TSU_TS4   =     (0x00000180UL),  // Timestamp 4
	TSU_TS5   =     (0x00000184UL),  // Timestamp 5
	TSU_TS6   =     (0x00000188UL),  // Timestamp 6
	TSU_TS7   =     (0x0000018CUL),  // Timestamp 7
	TSU_TS8   =     (0x00000190UL),  // Timestamp 8
	TSU_TS9   =     (0x00000194UL),  // Timestamp 9
	TSU_TS10  =     (0x00000198UL),  // Timestamp 10
	TSU_TS11  =     (0x0000019CUL),  // Timestamp 11
	TSU_TS12  =     (0x000001A0UL),  // Timestamp 12
	TSU_TS13  =     (0x000001A4UL),  // Timestamp 13
	TSU_TS14  =     (0x000001A8UL),  // Timestamp 14
	TSU_TS15  =     (0x000001ACUL),  // Timestamp 15
	TSU_ATB   =     (0x000001B0UL),  // Actual Timebase
};

#define TSU_TSCFG_RES2		GENMASK(31, 16)
#define TSU_TSCFG_TBPRE_MASK	GENMASK(15, 8)
#define TSU_TSCFG_RES1_MASK	GENMASK(7, 3)
#define TSU_TSCFG_SCP		BIT(2)
#define TSU_TSCFG_TBCS		BIT(1)
#define TSU_TSCFG_TSUE		BIT(0)

#define TSU_TSCFG_TBPRE_SHIFT	8
#define TSU_TSCFG_TBPRE_MIN	1
#define TSU_TSCFG_TBPRE_MAX	256

#define TSU_TSS1_TSL_MASK	GENMASK(31, 16)
#define TSU_TSS1_TSN_MASK	GENMASK(15, 0)

#define TSU_TSS2_RES2_MASK	GENMASK(31, 16)
#define TSU_TSS2_ITBG_MASK	GENMASK(15, 14)
#define TSU_TSS2_NTSG_MASK	GENMASK(13, 12)
#define TSU_TSS2_RES1_MASK	GENMASK(11, 4)
#define TSU_TSS2_TSP_MASK	GENMASK(3, 0)

#define TSU_TSS2_ITBG_OFFSET	14
#define TSU_TSS2_NTSG_OFFSET	12

enum tsu_itbg_t {
	TSU_ITBG_NSC_NIT	= 0,	// Not support SOF Capture/Not support internal timebase
	TSU_ITBG_NSC_SIT	= 1,	// Not support SOF Capture/Support internal timebase
	TSU_ITBG_SSC_NIT	= 2,	// Support SOF Capture/Not support internal timebase
	TSU_ITBG_SSC_SIT	= 3	// Support SOF Capture/Support internal timebase
};

static bool tsu_support_internal_timebase(struct aic_mcan_dev *cdev)
{
	u32 tts2 = aic_mcan_read(cdev, TSU_TSS2);

	tts2 = (tts2 & TSU_TSS2_ITBG_MASK) >> TSU_TSS2_ITBG_OFFSET;
	return (tts2 == TSU_ITBG_NSC_SIT) || tts2 == (TSU_ITBG_SSC_SIT);
}

static bool tsu_support_capture_at_sof(struct aic_mcan_dev *cdev)
{
	u32 tts2 = aic_mcan_read(cdev, TSU_TSS2);

	tts2 = (tts2 & TSU_TSS2_ITBG_MASK) >> TSU_TSS2_ITBG_OFFSET;
	return (tts2 == TSU_ITBG_SSC_SIT) || (tts2 == TSU_ITBG_SSC_NIT);
}

/**
 * @brief configure the TSU
 * @param can_ptr	pointer to can node
 * @param enable	TRUE=enable TSU, FALSE=disable TSU
 * @param tbcs		time base counter select (according M_CAN manual)
 * @param scp		select capture position: EOF/SOF (according M_CAN manual)
 * @param tbpre		time base prescaler - human readable range 1-256 (according M_CAN manual)
 */
void aic_tsu_config(struct aic_mcan_dev *cdev, bool enable,
		    enum tsu_tbcs_t tbcs, enum tsu_scp_t scp, u16 tbpre)
{
	u32 value = 0;

	if (enable)
		value |= TSU_TSCFG_TSUE;
	else
		value &= ~TSU_TSCFG_TSUE;

	if (!tsu_support_internal_timebase(cdev)) {
		if (tbcs == TSU_INTERNEL_COUNTER)
			dev_warn(cdev->dev, "TSU: internal timebase not supported\n");
		tbcs = TSU_EXTERNEL_COUNTER;
	}

	if (!tsu_support_capture_at_sof(cdev)) {
		if (scp == TSU_CAP_AT_SOF)
			dev_warn(cdev->dev, "TSU: capture at SOF not supported\n");
		scp = TSU_CAP_AT_EOF;
	}

	if (tbcs)
		value |= TSU_TSCFG_TBCS;
	if (scp)
		value |= TSU_TSCFG_SCP;

	if (tbpre < TSU_TSCFG_TBPRE_MIN) {
		dev_warn(cdev->dev, "TSU: time base prescaler out of range\n");
		tbpre = TSU_TSCFG_TBPRE_MIN;
	}
	if (tbpre > TSU_TSCFG_TBPRE_MAX) {
		dev_warn(cdev->dev, "TSU: time base prescaler out of range\n");
		tbpre = TSU_TSCFG_TBPRE_MAX;
	}

	value |= (tbpre - 1) << TSU_TSCFG_TBPRE_SHIFT;
	aic_mcan_write(cdev, TSU_TSCFG, value);
}

u32 aic_tsu_get_timestamp(struct aic_mcan_dev *cdev, u8 ts_index)
{
	u16 ts_offset = 0;

	if (ts_index >= 16) {
		dev_warn(cdev->dev, "TSU: timestamp index out of range\n");
		return 0;
	}
	ts_offset = TSU_TS0 + (((u16)ts_index) << 2);

	return aic_mcan_read(cdev, ts_offset);
}
