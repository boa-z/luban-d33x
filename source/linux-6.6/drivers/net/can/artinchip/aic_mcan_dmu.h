/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Drivers for the extension-module DMU of M_CAN controller in ArtInChip SoC
 *
 * Copyright (C) 2025 ArtInChip Technology Co., Ltd.
 * Authors:  Deqiang Lin <deqiang.lin@artinchip.com>
 */

#ifndef _AIC_MCAN_DMU_H_
#define _AIC_MCAN_DMU_H_

#include "aic_mcan.h"

#define MCAN_DMU_TX_ELEMENT		0x200      // DMU TX  Element base address
#define MCAN_DMU_RX0_ELEMENT		0x280      // DMU RX0 Element base address
#define MCAN_DMU_RX1_ELEMENT		0x300      // DMU RX1 Element base address
#define MCAN_DMU_TXE_ELEMENT		0x380      // DMU TXE Element base address

#define MCAN_DMU_REG_ITN		0x3C4	// DMU Internals Register
#define MCAN_DMU_REG_CREL		0x3C0	// DMU Core Release Register
#define MCAN_DMU_REG_IR			0x3CC	// DMU Interrupts Register
#define MCAN_DMU_REG_IE			0x3D0	// DMU Interrupt Enable Register
#define MCAN_DMU_REG_CFG		0x3D4	// DMU Configuration Register
#define MCAN_DMU_REG_DMACFG		0x3E0	// DMU DMA Configuration Register

#define MCAN_DMU_ITN_DTEAIA	BIT(19)
#define MCAN_DMU_ITN_DR0AIA	BIT(17)
#define MCAN_DMU_ITN_DTAIA	BIT(16)
#define MCAN_DMU_ITN_TXER	BIT(3)
#define MCAN_DMU_ITN_RX1R	BIT(2)
#define MCAN_DMU_ITN_RX0R	BIT(1)
#define MCAN_DMU_ITN_TXR	BIT(0)

#define MCAN_DMU_IE_ALL		0x7f3fff7f

#define MCAN_DMU_DMACFG_DTPEN	BIT(10)
#define MCAN_DMU_DMACFG_WBAE	BIT(9)
#define MCAN_DMU_DMACFG_TXEDBE	BIT(7)
#define MCAN_DMU_DMACFG_TXEDSE	BIT(6)
#define MCAN_DMU_DMACFG_RX1DBE	BIT(5)
#define MCAN_DMU_DMACFG_RX1DSE	BIT(4)
#define MCAN_DMU_DMACFG_RX0DBE	BIT(3)
#define MCAN_DMU_DMACFG_RX0DSE	BIT(2)
#define MCAN_DMU_DMACFG_TXDBE	BIT(1)
#define MCAN_DMU_DMACFG_TXDSE	BIT(0)

enum dmu_element_type {
	DMU_ELEMENT_RX0 = 0,
	DMU_ELEMENT_RX1,
	DMU_ELEMENT_TXE,
};

static inline void aic_dmu_enable(struct aic_mcan_dev *cdev, bool enable)
{
	u32 value = 0;

	value = aic_mcan_read(cdev, MCAN_DMU_REG_DMACFG);
	if (enable)
		value |= MCAN_DMU_DMACFG_DTPEN | MCAN_DMU_DMACFG_WBAE;
	else
		value &= ~(MCAN_DMU_DMACFG_DTPEN | MCAN_DMU_DMACFG_WBAE);

	aic_mcan_write(cdev, MCAN_DMU_REG_DMACFG, value);
}

static inline bool aic_dmu_rx_fifo_empty(struct aic_mcan_dev *cdev,
					 enum dmu_element_type ele_type)
{
	u32 mask = MCAN_DMU_ITN_RX0R;
	u32 value = 0;

	if (ele_type == DMU_ELEMENT_RX1)
		mask = MCAN_DMU_ITN_RX1R;
	else if (ele_type == DMU_ELEMENT_TXE)
		mask = MCAN_DMU_ITN_TXER;

	value = aic_mcan_read(cdev, MCAN_DMU_REG_ITN);
	return !(value & mask);
}

static inline bool aic_dmu_tx_fifo_full(struct aic_mcan_dev *cdev)
{
	u32 value = 0;

	value = aic_mcan_read(cdev, MCAN_DMU_REG_ITN);

	/* Check if FIFO full */
	return !(value & MCAN_DMU_ITN_TXR);
}

static inline int
aic_dmu_read_fifo(struct aic_mcan_dev *cdev,
		  unsigned int offset, void *val, size_t val_count)
{
	u32 *value = (u32 *)val;
	size_t i = 0;

	for (i = 0; i < val_count; i++)
		value[i] = cdev->ops->read_reg(cdev, offset + i * sizeof(u32));

	return 0;
}

static inline int
aic_dmu_write_fifo(struct aic_mcan_dev *cdev,
		   unsigned int offset, const void *val, size_t val_count)
{
	u32 *value = (u32 *)val;
	size_t i = 0;

	for (i = 0; i < val_count; i++)
		cdev->ops->write_reg(cdev, offset + i * sizeof(u32), value[i]);

	return 0;
}

static inline int aic_dmu_enable_dma(struct aic_mcan_dev *cdev, bool enable)
{
	u32 value = 0;

	value = aic_mcan_read(cdev, MCAN_DMU_REG_DMACFG);
	if (enable)
		value |= MCAN_DMU_DMACFG_TXEDBE | MCAN_DMU_DMACFG_TXEDSE |
			MCAN_DMU_DMACFG_RX0DBE | MCAN_DMU_DMACFG_RX0DSE |
			MCAN_DMU_DMACFG_TXDBE | MCAN_DMU_DMACFG_TXDSE;
	else
		value &= ~(MCAN_DMU_DMACFG_TXEDBE | MCAN_DMU_DMACFG_TXEDSE |
			MCAN_DMU_DMACFG_RX0DBE | MCAN_DMU_DMACFG_RX0DSE |
			MCAN_DMU_DMACFG_TXDBE | MCAN_DMU_DMACFG_TXDSE);

	aic_mcan_write(cdev, MCAN_DMU_REG_DMACFG, value);

	value = aic_mcan_read(cdev, MCAN_DMU_REG_ITN);
	value |= MCAN_DMU_ITN_DTEAIA | MCAN_DMU_ITN_DR0AIA | MCAN_DMU_ITN_DTAIA;
	aic_mcan_write(cdev, MCAN_DMU_REG_ITN, value);

	return 0;
}

#endif
