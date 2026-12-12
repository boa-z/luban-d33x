/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Drivers for the extension-module TSU of M_CAN controller in ArtInChip SoC
 *
 * Copyright (C) 2025 ArtInChip Technology Co., Ltd.
 * Authors:  Deqiang Lin <deqiang.lin@artinchip.com>
 */

#ifndef _AIC_MCAN_TSU_H_
#define _AIC_MCAN_TSU_H_

#include <linux/types.h>

struct aic_mcan_dev;

/* Timebase Counter Select (TBCS) */
enum tsu_tbcs_t {
	TSU_INTERNEL_COUNTER = 0,
	TSU_EXTERNEL_COUNTER = 1
};

/* Select Capture Position (SCP) */
enum tsu_scp_t {
	TSU_CAP_AT_EOF = 0,
	TSU_CAP_AT_SOF = 1
};

void aic_tsu_config(struct aic_mcan_dev *cdev, bool enable,
		    enum tsu_tbcs_t tbcs, enum tsu_scp_t scp, uint16_t tbpre);
u32 aic_tsu_get_timestamp(struct aic_mcan_dev *cdev, uint8_t ts_index);

#endif
