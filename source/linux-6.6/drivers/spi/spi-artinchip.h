/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Copyright (c) 2021-2025, ArtInChip Technology Co., Ltd
 * Author: Dehuang Wu <dehuang.wu@artinchip.com>
 */

#include <linux/regulator/consumer.h>
#include <linux/bits.h>

#ifndef _AIC_SPI_H_
#define _AIC_SPI_H_

#define SPI_FIFO_DEPTH		64
#define SPI_MAX_FREQUENCY	133000000
#define AIC_SPI_MAX_XFER_SIZE	0xffffff

/* SPI Registers offset */
#define SPI_REG_VER		(0x00)
#define SPI_REG_GCR		(0x04)
#define SPI_REG_TCR		(0x08)
#define SPI_REG_PCR		(0x0c)
#define SPI_REG_ICR		(0x10)
#define SPI_REG_ISR		(0x14)
#define SPI_REG_FCR		(0x18)
#define SPI_REG_FSR		(0x1C)
#define SPI_REG_WCR		(0x20)
#define SPI_REG_CCR		(0x24)
#define SPI_REG_MISC	(0x28)
#define SPI_REG_DDC		(0x2C)
#define SPI_REG_BCR		(0x30)
#define SPI_REG_MTC		(0x34)
#define SPI_REG_BCC		(0x38)
#define SPI_REG_OPI		(0x3C)
#define SPI_REG_BTC		(0x40)
#define SPI_REG_BCLK		(0x44)
#define SPI_REG_TBR		(0x48)
#define SPI_REG_RBR		(0x4C)
#define SPI_REG_DCR		(0x88)
#define SPI_REG_IDMA_TXLEN	(0x08C)
#define SPI_REG_IDMA_RXLEN	(0x090)
#define SPI_REG_IDMA_TXADDR	(0x094)
#define SPI_REG_IDMA_RXADDR	(0x098)
#define SPI_REG_IDMA_BTCFG	(0x09C)
#define SPI_REG_TXDATA		(0x200)
#define SPI_REG_RXDATA		(0x300)

/* SPI Global Control Register Bit Fields & Masks */
#define GCR_BIT_EN		BIT(0)
#define GCR_BIT_MODE		BIT(1)
#define GCR_BIT_RXIDMA_EN	BIT(3)
#define GCR_BIT_TXIDMA_EN	BIT(4)
#define GCR_BIT_PAUSE		BIT(7)
#define GCR_BIT_SRST		BIT(31)

/* SPI Transfer Control Register Bit Fields & Masks */
#define TCR_BIT_CPHA		BIT(0)
#define TCR_BIT_CPOL		BIT(1)
#define TCR_BIT_SPOL		BIT(2)
#define TCR_BIT_SSCTL		BIT(3)
#define TCR_BIT_SS_OWNER	BIT(6)
#define TCR_BIT_SS_LEVEL	BIT(7)
#define TCR_BIT_DHB		BIT(8)
#define TCR_BIT_DDB		BIT(9)
#define TCR_BIT_RPSM		BIT(10)
#define TCR_BIT_RXINDLY_EN      BIT(11)
#define TCR_BIT_FBS		BIT(12)
#define TCR_BIT_RXDLY_DIS       BIT(13)
#define TCR_BIT_SDDM		BIT(14)
#define TCR_BIT_3WIRE		BIT(25)
#define TCR_3WIRE_DE_DIRECT	(BIT(22) | BIT(20))
#define TCR_BIT_XCH		BIT(31)
#define TCR_BIT_SS_SEL_OFF	(4)
#define TCR_BIT_SS_SEL_MSK	GENMASK(5, 4)

/* SPI Phase Control Register Bit Fields & Masks */
#define PCR_BIT_TX_EN_MSK	BIT(15)
#define PCR_BIT_RX_EN_MSK	BIT(12)
#define PCR_BIT_TX_PHASE_MSK	BIT(14)
#define PCR_BIT_TX_CLK_MSK	GENMASK(2, 0)
#define PCR_BIT_TX_CLK_VAL(v)	(((v) << 0) & PCR_BIT_TX_CLK_MSK)
#define PCR_BIT_RX_PHASE_OFS	(4)
#define PCR_BIT_RX_PHASE_MSK	(0XFUL << PCR_BIT_RX_PHASE_OFS)
#define PCR_BIT_RX_PHASE_VAL(v)	(((v) << PCR_BIT_RX_PHASE_OFS) & PCR_BIT_RX_PHASE_MSK)

/* SPI Interrupt Control Register Bit Fields & Masks */
#define ICR_BIT_RX_RDY		BIT(0)
#define ICR_BIT_RX_EMP		BIT(1)
#define ICR_BIT_RX_FULL		BIT(2)
#define ICR_BIT_TX_ERQ		BIT(4)
#define ICR_BIT_TX_EMP		BIT(5)
#define ICR_BIT_TX_FULL		BIT(6)
#define ICR_BIT_RX_OVF		BIT(8)
#define ICR_BIT_RX_UDR		BIT(9)
#define ICR_BIT_TX_OVF		BIT(10)
#define ICR_BIT_TX_UDR		BIT(11)
#define ICR_BIT_TC		BIT(12)
#define ICR_BIT_SSI		BIT(13)
#define ICR_BIT_IDMA_ERROR      BIT(20)
#define ICR_BIT_RXFIFO_UNALIGN  BIT(21)
#define ICR_BIT_RXIDMA_DONE     BIT(22)
#define ICR_BIT_TXIDMA_DONE     BIT(23)
#define ICR_BIT_GPDMA_SRC_DONE  BIT(24)
#define ICR_BIT_GPDMA_DST_DONE  BIT(25)
#define ICR_BIT_ERRS		(ICR_BIT_TX_OVF | ICR_BIT_RX_UDR | \
				 ICR_BIT_RX_OVF)
#define ICR_BIT_ALL_MSK		(0x77 | (0x3f << 8) | (0xff << 16))
/*
 * Every source a transfer may arm. The arming sites enable a subset of it,
 * so tearing a transfer down has to clear the whole set -- anything left
 * set would leak into the next transfer.
 */
#define ICR_BIT_XFER_MSK	(ICR_BIT_TC | ICR_BIT_RXIDMA_DONE | \
				 ICR_BIT_ERRS | ICR_BIT_IDMA_ERROR)

/* SPI Interrupt Status Register Bit Fields & Masks */
#define ISR_BIT_RX_RDY		BIT(0)
#define ISR_BIT_RX_EMP		BIT(1)
#define ISR_BIT_RX_FULL		BIT(2)
#define ISR_BIT_TX_RDY		BIT(4)
#define ISR_BIT_TX_EMP		BIT(5)
#define ISR_BIT_TX_FULL		BIT(6)
#define ISR_BIT_RX_OVF		BIT(8)
#define ISR_BIT_RX_UDR		BIT(9)
#define ISR_BIT_TX_OVF		BIT(10)
#define ISR_BIT_TX_UDR		BIT(11)
#define ISR_BIT_TC		BIT(12)
#define ISR_BIT_SSI		BIT(13)
#define ISR_BIT_IDMA_ERROR	BIT(20)
#define ISR_BIT_RXFIFO_UNALIGN	BIT(21)
#define ISR_BIT_RXIDMA_DONE	BIT(22)
#define ISR_BIT_TXIDMA_DONE	BIT(23)
#define ISR_BIT_GPDMA_SRC_DONE	BIT(24)
#define ISR_BIT_GPDMA_DST_DONE	BIT(25)
#define ISR_BIT_ERRS		(ISR_BIT_TX_OVF | ISR_BIT_RX_UDR | \
				 ISR_BIT_RX_OVF)
#define ISR_BIT_ALL_MSK		(0x77 | (0x3f << 8) | (0x3f << 20))

/* SPI FIFO Control Register Bit Fields & Masks */
#define FCR_BIT_RX_LEVEL_MSK	GENMASK(7, 0)
#define FCR_BIT_RX_DMA_EN	BIT(8)
#define FCR_BIT_GPDMA_WORD_EN	BIT(11)
#define FCR_BIT_RX_RST		BIT(15)
#define FCR_BIT_TX_LEVEL_MSK	GENMASK(23, 16)
#define FCR_BIT_TX_DMA_EN	BIT(24)
#define FCR_BIT_TX_RST		BIT(31)
#define FCR_BIT_DMA_EN_MSK	(FCR_BIT_TX_DMA_EN | FCR_BIT_RX_DMA_EN)

/* SPI FIFO Status Register Bit Fields & Masks */
#define FSR_BIT_RX_CNT_MSK	GENMASK(7, 0)
#define FSR_BIT_RB_CNT_MSK	GENMASK(14, 12)
#define FSR_BIT_RB_WR_EN	BIT(15)
#define FSR_BIT_TX_CNT_MSK	GENMASK(23, 16)
#define FSR_BIT_TB_CNT_MSK	GENMASK(30, 28)
#define FSR_BIT_TB_WR_EN	BIT(31)
#define FSR_BIT_RXCNT_OFF	(0)
#define FSR_BIT_TXCNT_OFF	(16)

/* SPI Wait Clock Register Bit Fields & Masks */
#define WCR_BIT_WCC_MSK		GENMASK(15, 0)
#define WCR_BIT_SWC_MSK		GENMASK(19, 16)

/* SPI Clock Control Register Bit Fields & Masks */
#define CCR_BIT_CDR2_OFF	(0)
#define CCR_BIT_CDR1_OFF	(8)
#define CCR_BIT_CDR2_MSK	GENMASK(7, 0)
#define CCR_BIT_CDR1_MSK	GENMASK(11, 8)
#define CCR_BIT_DRS		BIT(12)

/* SPI Miscellaneous Confiuration Register Bit Fields & Masks */
#define MISC_BIT_DF_EN_MSK		BIT(0)
#define MISC_BIT_DF_DCS_MSK		BIT(1)
#define MISC_BIT_DF_SWAP_MSK	BIT(2)
#define MISC_BIT_DF_CACNT_OFF	(4)
#define MISC_BIT_DF_CACNT_MSK	GENMASK(7, 4)
#define MISC_BIT_TI_EN_MSK		BIT(8)
#define MISC_BIT_BM_FIFO_MSK	BIT(11)
#define MISC_BIT_BM_BCNT_MSK	GENMASK(17, 12)
#define MISC_BIT_DTR_DUMMY_OFF	(20)
#define MISC_BIT_DTR_DUMMY_MSK	GENMASK(23, 20)
#define MISC_BIT_DTR_EN_MSK		BIT(24)
#define MISC_BIT_DTR_CFG_MSK	(BIT(24) | GENMASK(31, 28) | MISC_BIT_DTR_DUMMY_MSK)

#define MISC_BIT_DTR_SDR_OFF	(28)
#define MISC_BIT_DTR_SDR_MSK	GENMASK(31, 28)

/* DTR Delay Chain Confiuration Register Bit Fields & Masks */
#define DDC_BIT_TX_DLY_CHAIN_EN_MSK	BIT(0)
#define DDC_BIT_RX_DLY_CHAIN_EN_MSK	BIT(1)
#define DDC_BIT_TX_DLY_CHAIN_OFF	(4)
#define DDC_BIT_TX_DLY_CHAIN_MSK	GENMASK(8, 4)
#define DDC_BIT_RX_DLY_CHAIN_OFF	(12)
#define DDC_BIT_RX_DLY_CHAIN_MSK	GENMASK(16, 12)

/* SPI OPI Mode Configuration Register Bit Fields & Masks */
#define OPIC_BIT_OPI_EN_MSK		BIT(0)
#define OPIC_BIT_DQS_EN_MSK		BIT(1)
#define OPIC_BIT_DQS_DLY_EN_MSK	BIT(2)
#define OPIC_BIT_DUMMY_CNT_OFF		(8)
#define OPIC_BIT_DUMMY_CNT_MSK	GENMASK(15, 8)

/* SPI Master Burst Counter Register Bit Fields & Masks */
#define BCR_BIT_CNT_MSK		GENMASK(23, 0)

/* SPI Master Transmit Counter reigster */
#define MTC_BIT_CNT_MSK		GENMASK(23, 0)

/* SPI Master Burst Control Counter reigster Bit Fields & Masks */
#define BCC_BIT_STC_MSK		GENMASK(23, 0)
#define BCC_BIT_DBC_OFF		(24)
#define BCC_BIT_DBC_MSK		GENMASK(27, 24)
#define BCC_BIT_DUAL_MODE	BIT(28)
#define BCC_BIT_QUAD_MODE	BIT(29)

#define BTC_BIT_WM_OFS		(0)
#define BTC_BIT_WM_MSK		GENMASK(1, 0)
#define BTC_BIT_WM_BYTE		(0x0)
#define BTC_BIT_WM_BIT_3WIRE	(0x2)
#define BTC_BIT_WM_BIT_STD	(0x3)
#define BTC_BIT_SS_SEL_OFS	(2)
#define BTC_BIT_SS_SEL_MSK	GENMASK(3, 2)
#define BTC_BIT_SPOL_OFS	(5)
#define BTC_BIT_SPOL_MSK	BIT(5)
#define BTC_BIT_SS_OWNER_OFS	(6)
#define BTC_BIT_SS_OWNER_MSK	BIT(6)
#define BTC_BIT_SS_LEVEL_OFS	(7)
#define BTC_BIT_SS_LEVEL_MSK	BIT(7)
#define BTC_BIT_TX_BIT_LEN_OFS	(8)
#define BTC_BIT_TX_BIT_LEN_MSK	GENMASK(13, 8)
#define BTC_BIT_RX_BIT_LEN_OFS	(16)
#define BTC_BIT_RX_BIT_LEN_MSK	GENMASK(21, 16)
#define BTC_BIT_XFER_COMP_OFS	(25)
#define BTC_BIT_XFER_COMP_MSK	BIT(25)
#define BTC_BIT_SAMP_MODE_OFS	(30)
#define BTC_BIT_SAMP_MODE_MSK	BIT(30)
#define BTC_BIT_XFER_EN_OFS	(31)
#define BTC_BIT_XFER_EN_MSK	BIT(31)

#define DCR_BIT_DMA_CYCLE_MSK	GENMASK(4, 0)

/* SPI IDMA Burst Control Register Bit Fields & Masks */
#define IDMA_BTCFG_BUS_WIDTH_MSK	GENMASK(2, 0)
#define IDMA_BTCFG_BUS_WIDTH(v)		((v) & IDMA_BTCFG_BUS_WIDTH_MSK)
#define IDMA_BTCFG_TX_BURST_OFF		(8)
#define IDMA_BTCFG_TX_BURST_MSK		GENMASK(9, 8)
#define IDMA_BTCFG_TX_BURST(v)		(((v) << 8) & IDMA_BTCFG_TX_BURST_MSK)
#define IDMA_BTCFG_RX_BURST_OFF		(10)
#define IDMA_BTCFG_RX_BURST_MSK		GENMASK(11, 10)
#define IDMA_BTCFG_RX_BURST(v)		(((v) << 10) & IDMA_BTCFG_RX_BURST_MSK)
#define IDMA_BTCFG_AUTO_LEN		BIT(12)
#define IDMA_BTCFG_RX_PRI_EN		BIT(13)

#define BCLK_BIT_PHASE_EN_MSK	BIT(28)

/* spi_device mode options, only can be used in AIC controller */
#define SPI_DUMMY_FILL_ONE	BIT(30)
#define SPI_RECEIVE_ALL_BURST	BIT(31)

#define AIC_SPI_DEV_NAME	"spi"
#define AIC_SPI_BUS_MASK(bus)	BIT(bus)

#define AIC_SPI_DMA_RX(ch)	(DMASRC_SPI0_RX + ch)
#define AIC_SPI_DMA_TX(ch)	(DMADST_SPI0_TX + ch)

/**
 * struct aic_qspi_caps - QSPI IP hardware capabilities
 * @has_dtr:  DTR (Double Transfer Rate) mode supported
 * @has_opi:  OPI (Octal Peripheral Interface) mode supported
 * @has_disp: LCD display mode supported
 */
struct aic_qspi_caps {
	bool has_dtr;
	bool has_opi;
	bool has_disp;
};
#endif
