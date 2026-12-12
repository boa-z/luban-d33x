// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2021-2026, ArtInChip Technology Co., Ltd
 * Author: Dehuang Wu <dehuang.wu@artinchip.com>
 */

#include <linux/init.h>
#include <linux/module.h>
#include <linux/spinlock.h>
#include <linux/interrupt.h>
#include <linux/uaccess.h>
#include <linux/delay.h>
#include <linux/errno.h>
#include <linux/err.h>
#include <linux/io.h>
#include <linux/of.h>
#include <linux/bits.h>
#include <linux/clk.h>
#include <linux/pinctrl/consumer.h>
#include <linux/spi/spi.h>
#include <linux/gpio.h>
#include <linux/reset.h>
#include <linux/platform_device.h>
#include <linux/spi/spi.h>
#include <linux/spi/spi_bitbang.h>
#include <asm/cacheflush.h>
#include <linux/dmaengine.h>
#include <linux/dma-mapping.h>
#include <linux/spi/spi-mem.h>
#include <linux/iopoll.h>

#include "../dma/artinchip-dma.h"
#include "internals.h"
#include "spi-artinchip.h"

#define AIC_SPI_POLL_TIMEOUT_US	100000
/*
 * Upper bound for the busy-wait. The wait starts after the FIFO pump is done,
 * so only a few byte-times are left. The tmo used by the sleeping variant
 * (which adds a fixed +200ms slack) is meant for the scheduler, not as a
 * spin bound.
 */
#define AIC_SPI_POLL_XFER_TIMEOUT_US	10000	/* 10ms */

enum spi_mode_type {
	SINGLE_HALF_DUPLEX_RX,
	SINGLE_HALF_DUPLEX_TX,
	SINGLE_FULL_DUPLEX_RX_TX,
	DUAL_HALF_DUPLEX_RX,
	DUAL_HALF_DUPLEX_TX,
	QUAD_HALF_DUPLEX_RX,
	QUAD_HALF_DUPLEX_TX,
	MODE_TYPE_NULL,
};

#define SINGLE_MODE		0x01010101U
#define DUAL_OUTPUT_MODE	0x01010102U
#define DUAL_IO_MODE		0x01020202U
#define QUAD_OUTPUT_MODE	0x01010104U
#define QUAD_IO_MODE		0x01040404U
#define QPI_MODE		0x04040404U
#define OCTAL_OUTPUT_MODE	0x01010108U
#define OCTAL_IO_MODE		0x01080808U
#define OPI_MODE		0x08080808U
#define AIC_SPI_MEM_OP_HEAD_MAX	16

#define SPI_DUAL_MODE		1
#define SPI_QUAD_MODE		2
#define SPI_SINGLE_MODE		4
#define SPI_DMA_RX		BIT(0)
#define SPI_DMA_TX		BIT(1)
#define SPINOR_OP_READ_1_1_2	0x3b	/* Read data bytes (Dual SPI) */
#define SPINOR_OP_READ_1_1_4	0x6b	/* Read data bytes (Quad SPI) */
#define SPINOR_OP_READ4_1_1_2	0x3c	/* Read data bytes (Dual SPI) */
#define SPINOR_OP_READ4_1_1_4	0x6c	/* Read data bytes (Quad SPI) */

enum aic_spi_rx_delay_mode {
	RX_SAMP_DLY_NONE,
	RX_SAMP_DLY_90,
	RX_SAMP_DLY_180,
	RX_SAMP_DLY_270,
	RX_SAMP_DLY_360,
	RX_SAMP_DLY_450,
	RX_SAMP_DLY_540,
	RX_SAMP_DLY_630,
	RX_SAMP_DLY_720,
	RX_SAMP_DLY_810,
	RX_SAMP_DLY_900,
	RX_SAMP_DLY_990,
	RX_SAMP_DLY_1080,
	RX_SAMP_DLY_AUTO
};

enum aic_spi_tx_clk_mode {
	TX_CLK_DLY_NONE,
	TX_CLK_DLY_90,
	TX_CLK_DLY_180,
	TX_CLK_DLY_270,
	TX_CLK_DLY_360
};

struct aic_spi {
	struct device *dev;
	struct spi_controller *ctlr;
	void __iomem *base_addr;
	struct clk *mclk;
	struct reset_control *rst;
	struct dma_chan *dma_rx;
	struct dma_chan *dma_tx;
	dma_addr_t dma_addr_rx;
	dma_addr_t dma_addr_tx;
	enum spi_mode_type mode_type;
	/*
	 * ISR bit that ends the transfer in flight. It is the last stage of
	 * that direction's data path, and the only done bit armed in ICR, so
	 * the ISR can test it instead of "any done bit".
	 */
	u32 done_bit;
	unsigned int irq;
	u32 id;
	char dev_name[48];
	spinlock_t lock;
	bool bit_mode;
	u32 rx_samp_dly;
	u32 tx_data_dly;
	u32 tx_clk_dly;
	u32 dtr_tx_dly_chain;
	u32 dtr_rx_dly_chain;
	const struct aic_qspi_caps *caps;
};

struct aic_spi_platform_data {
	int cs_num;
	char regulator_id[16];
	struct regulator *regulator;
};

static ssize_t aic_spi_status_show(struct device *dev,
				   struct device_attribute *attr, char *buf);

static s32 spi_ctlr_set_cs_num(u32 chipselect, void __iomem *base_addr)
{
	u32 val;

	val = readl(base_addr + SPI_REG_TCR);
	val &= ~TCR_BIT_SS_SEL_MSK;
	val |= (chipselect << TCR_BIT_SS_SEL_OFF);
	writel(val, base_addr + SPI_REG_TCR);

	return 0;
}

static inline void spi_ctlr_cfg_tc(u32 mode, void __iomem *base_addr)
{
	u32 val = readl(base_addr + SPI_REG_TCR);

	if (mode & SPI_CPOL)
		val |= TCR_BIT_CPOL;
	else
		val &= ~TCR_BIT_CPOL;

	if (mode & SPI_CPHA)
		val |= TCR_BIT_CPHA;
	else
		val &= ~TCR_BIT_CPHA;

	if (mode & SPI_CS_HIGH)
		val &= ~TCR_BIT_SPOL;
	else
		val |= TCR_BIT_SPOL;

	if (mode & SPI_LSB_FIRST)
		val |= TCR_BIT_FBS;
	else
		val &= ~TCR_BIT_FBS;

	if (mode & SPI_DUMMY_FILL_ONE)
		val |= TCR_BIT_DDB;
	else
		val &= ~TCR_BIT_DDB;

	if (mode & SPI_RECEIVE_ALL_BURST)
		val &= ~TCR_BIT_DHB;
	else
		val |= TCR_BIT_DHB;

	if (mode & SPI_3WIRE) {
		val |= TCR_BIT_3WIRE;
		val |= TCR_3WIRE_DE_DIRECT;
	} else {
		val &= ~TCR_BIT_3WIRE;
		val &= ~TCR_3WIRE_DE_DIRECT;
	}

	val &= ~TCR_BIT_SSCTL;

	writel(val, base_addr + SPI_REG_TCR);
}

static u32 spi_get_best_div_param(u32 spiclk, u32 mclk, u32 *div)
{
	u32 cdr1_clk, cdr2_clk, cdr1_clkt, cdr2_clkt;
	s32 cdr2, cdr1;

	/* Get the best cdr1 param if going to use cdr1 */
	cdr1 = 0;
	while ((mclk >> cdr1) > spiclk)
		cdr1++;
	if (cdr1 > 0xF)
		cdr1 = 0xF;

	/* Get the best cdr1 value around bus clk*/
	cdr1_clk = mclk >> cdr1;
	if (cdr1 > 0 && (cdr1_clk < spiclk)) {
		cdr1_clkt = mclk >> (cdr1 - 1);
		if ((cdr1_clkt - spiclk) < (spiclk - cdr1_clk))
			cdr1--;
	}

	/* Get the best cdr2 param if going to use cdr2 */
	cdr2 = (s32)(mclk / (spiclk * 2)) - 1;
	if (cdr2 < 0)
		cdr2 = 0;
	if (cdr2 > 0xFF)
		cdr2 = 0xFF;

	cdr2_clk = mclk / (2 * cdr2 + 1);
	if ((cdr2 < 0xFF) && (cdr2_clk > spiclk)) {
		cdr2_clkt = mclk / (2 * (cdr2 + 1) + 1);
		if ((spiclk - cdr2_clkt) < (cdr2_clk - spiclk))
			cdr2++;
	}

	/* cdr1 param vs cdr2 param, use the best */
	cdr1_clk = mclk >> cdr1;
	cdr2_clk = mclk / (2 * cdr2 + 1);

	if (cdr1_clk == spiclk) {
		*div = cdr1;
		return 0;
	} else if (cdr2_clk == spiclk) {
		*div = cdr2;
		return 1;
	} else if ((cdr2_clk < spiclk) && (cdr1_clk < spiclk)) {
		/* Two clks less than expect clk, use the larger one */
		if (cdr2_clk > cdr1_clk) {
			*div = cdr2;
			return 1;
		}
		*div = cdr1;
		return 0;
	}
	/*
	 * 1. Two clks great than expect clk, use least one
	 * 2. There is one clk less than expect clk, use it
	 */
	if (cdr2_clk < cdr1_clk) {
		*div = cdr2;
		return 1;
	}
	*div = cdr1;
	return 0;
}

static void spi_ctlr_set_work_mode(void __iomem *base_addr, int mode)
{
	u32 val;

	val = readl(base_addr + SPI_REG_BTC);
	val &= ~(BTC_BIT_WM_MSK);
	val |= (mode & BTC_BIT_WM_MSK);
	writel(val, base_addr + SPI_REG_BTC);
}

static s32 spi_ctlr_bit_mode_set_cs_num(u32 chipselect, void __iomem *base_addr)
{
	u32 val;

	if (chipselect != 0)
		return -EINVAL;

	val = readl(base_addr + SPI_REG_BTC);
	val &= ~BTC_BIT_SS_SEL_MSK;
	val |= (chipselect << BTC_BIT_SS_SEL_OFS);
	writel(val, base_addr + SPI_REG_BTC);

	return 0;
}

static inline void spi_ctlr_bit_mode_set_clk(u32 spiclk, u32 mclk,
					     void __iomem *base_addr)
{
	u32 div;

	/*
	 * mclk: module source clock
	 * spiclk: expected spi working clock
	 */

	if (spiclk == 0)
		spiclk = 1;
	div = mclk / (2 * spiclk) - 1;

	writel(div, base_addr + SPI_REG_BCLK);
}

static inline void spi_ctlr_bit_mode_start_xfer(void __iomem *base_addr)
{
	u32 val = readl(base_addr + SPI_REG_BTC);

	val |= BTC_BIT_XFER_EN_MSK;
	writel(val, base_addr + SPI_REG_BTC);
}

static inline void spi_ctlr_bit_mode_set_cs(struct aic_spi *aicspi, u32 high)
{
	u32 reg_val = readl(aicspi->base_addr + SPI_REG_BTC);

	if (high)
		reg_val |= BTC_BIT_SS_LEVEL_MSK;
	else
		reg_val &= ~BTC_BIT_SS_LEVEL_MSK;

	writel(reg_val, aicspi->base_addr + SPI_REG_BTC);
}

static inline void spi_ctlr_bit_mode_set_cs_level(struct aic_spi *aicspi,
						  bool level)
{
	u32 reg_val = readl(aicspi->base_addr + SPI_REG_BTC);

	if (level)
		reg_val |= BTC_BIT_SS_LEVEL_MSK;
	else
		reg_val &= ~BTC_BIT_SS_LEVEL_MSK;

	writel(reg_val, aicspi->base_addr + SPI_REG_BTC);
}

static inline void spi_ctlr_bit_mode_set_cs_pol(struct aic_spi *aicspi,
						bool high_active)
{
	u32 reg_val = readl(aicspi->base_addr + SPI_REG_BTC);

	if (high_active)
		reg_val &= ~BTC_BIT_SPOL_MSK;
	else
		reg_val |= BTC_BIT_SPOL_MSK;

	writel(reg_val, aicspi->base_addr + SPI_REG_BTC);
}

static inline void spi_ctlr_bit_mode_set_ss_owner(void __iomem *base_addr,
						  bool soft_ctrl)
{
	u32 val = readl(base_addr + SPI_REG_BTC);

	if (soft_ctrl)
		val |= BTC_BIT_SS_OWNER_MSK;
	else
		val &= ~BTC_BIT_SS_OWNER_MSK;

	writel(val, base_addr + SPI_REG_BTC);
}

static inline bool spi_ctlr_bit_mode_xfer_done(void __iomem *base_addr)
{
	u32 val;

	val = readl(base_addr + SPI_REG_BTC);
	if (val & BTC_BIT_XFER_EN_MSK)
		return false;
	if ((val & BTC_BIT_XFER_COMP_MSK) == 0)
		return false;
	return true;
}

static inline bool qspi_hw_check_gpdma_tx_done(void __iomem *base_addr)
{
    u32 val = readl(base_addr + SPI_REG_ISR);
    return ((val & ICR_BIT_GPDMA_DST_DONE) != 0);
}

static inline bool qspi_hw_check_gpdma_rx_done(void __iomem *base_addr)
{
    u32 val = readl(base_addr + SPI_REG_ISR);
    return ((val & ICR_BIT_GPDMA_SRC_DONE) != 0);
}

int qspi_wait_gpdma_tx_done(void __iomem *base_addr)
{
	unsigned int poll_time = 0x7ffffff;

    while (qspi_hw_check_gpdma_tx_done(base_addr) == false) {
		poll_time--;
		if (poll_time == 0)
			break;
		continue;
    }

	if (poll_time == 0) {
		return -1;
	}

    return 0;
}

int qspi_wait_gpdma_rx_done(void __iomem *base_addr)
{
	unsigned int poll_time = 0x7ffffff;

    while (qspi_hw_check_gpdma_rx_done(base_addr) == false) {
		poll_time--;
		if (poll_time == 0)
			break;
		continue;
    }

	if (poll_time == 0) {
		return -1;
	}

    return 0;
}

static inline bool spi_ctlr_bit_mode_rxsts_clear(void __iomem *base_addr)
{
	u32 val;

	val = readl(base_addr + SPI_REG_BTC);
	val &= ~(BTC_BIT_RX_BIT_LEN_MSK);
	val |= BTC_BIT_XFER_COMP_MSK;
	writel(val, base_addr + SPI_REG_BTC);
	udelay(1);
	val = readl(base_addr + SPI_REG_BTC);
	if (val & BTC_BIT_XFER_COMP_MSK)
		return false;
	return true;
}

static inline bool spi_ctlr_bit_mode_txsts_clear(void __iomem *base_addr)
{
	u32 val;

	val = readl(base_addr + SPI_REG_BTC);
	val &= ~(BTC_BIT_TX_BIT_LEN_MSK);
	val |= BTC_BIT_XFER_COMP_MSK;
	writel(val, base_addr + SPI_REG_BTC);
	udelay(1);
	val = readl(base_addr + SPI_REG_BTC);
	if (val & BTC_BIT_XFER_COMP_MSK)
		return false;
	return true;
}

static int spi_ctlr_bit_mode_read(struct aic_spi *aicspi, unsigned char *rx_buf,
				  unsigned int rx_len, unsigned long speed_hz,
				  unsigned char bits_per_word)
{
	int dolen, remain_bit, i;
	u32 val, rxbits;
	unsigned char *p;

	val = readl(aicspi->base_addr + SPI_REG_BTC);
	val |= BTC_BIT_XFER_COMP_MSK;
	writel(val, aicspi->base_addr + SPI_REG_BTC);

	p = rx_buf;
	remain_bit = rx_len * 8;

	while (remain_bit) {
		if (remain_bit < bits_per_word)
			break;

		rxbits = 0;
		dolen = (bits_per_word + 7) / 8;
		if (dolen > 4)
			dolen = 4;

		/* Configre rx length and start transfer */
		val = readl(aicspi->base_addr + SPI_REG_BTC);
		val |= bits_per_word << BTC_BIT_RX_BIT_LEN_OFS;
		val |= BTC_BIT_XFER_EN_MSK;
		writel(val, aicspi->base_addr + SPI_REG_BTC);

		while (!spi_ctlr_bit_mode_xfer_done(aicspi->base_addr))
			;
		while (!spi_ctlr_bit_mode_rxsts_clear(aicspi->base_addr))
			;

		/* Read rx bits */
		rxbits = readl(aicspi->base_addr + SPI_REG_RBR);
		for (i = 0; i < dolen; i++)
			p[i] = (rxbits >> (i * 8)) & 0xFF;
		p += dolen;
		remain_bit -= dolen * 8;
	}

	return rx_len;
}

static int spi_ctlr_bit_mode_write(struct aic_spi *aicspi,
				   unsigned char *tx_buf, unsigned int tx_len,
				   unsigned long speed_hz, unsigned char bits_per_word)
{
	int dolen, remain_bit, i;
	u32 val, txbits;
	unsigned char *p;

	val = readl(aicspi->base_addr + SPI_REG_BTC);
	val |= BTC_BIT_XFER_COMP_MSK;
	writel(val, aicspi->base_addr + SPI_REG_BTC);

	p = tx_buf;
	remain_bit = tx_len * 8;

	while (remain_bit) {
		if (remain_bit < bits_per_word)
			break;

		txbits = 0;
		dolen = (bits_per_word + 7) / 8;
		if (dolen > 4)
			dolen = 4;

		/* Prepare and write tx bits */
		for (i = 0; i < dolen; i++)
			txbits |= p[i] << (i * 8);
		writel(txbits, aicspi->base_addr + SPI_REG_TBR);

		/* Configure tx length and start transfer */
		val = readl(aicspi->base_addr + SPI_REG_BTC);
		val |= bits_per_word << BTC_BIT_TX_BIT_LEN_OFS;
		val |= BTC_BIT_XFER_EN_MSK;
		writel(val, aicspi->base_addr + SPI_REG_BTC);

		while (!spi_ctlr_bit_mode_xfer_done(aicspi->base_addr))
			;
		while (!spi_ctlr_bit_mode_txsts_clear(aicspi->base_addr))
			;

		p += dolen;
		remain_bit -= dolen * 8;
	}

	return tx_len;
}

static int aic_spi_bit_mode_transfer_one(struct spi_controller *ctlr,
					 struct spi_device *spi,
					 struct spi_transfer *t)
{
	struct aic_spi *aicspi = spi_controller_get_devdata(spi->controller);
	void __iomem *base_addr = aicspi->base_addr;
	u8 bits_per_word = t->bits_per_word;

	dev_dbg(aicspi->dev,
		"spi-%d: begin bit transfer, txbuf 0x%lx, rxbuf 0x%lx, len %d\n",
		spi->controller->bus_num, (unsigned long)t->tx_buf,
		(unsigned long)t->rx_buf, t->len);

	if ((!t->tx_buf && !t->rx_buf) || !t->len) {
		dev_err(aicspi->dev, "invalid bit mode parameters\n");
		return -EINVAL;
	}

	spi_ctlr_bit_mode_set_clk(t->speed_hz, clk_get_rate(aicspi->mclk),
				  base_addr);

	if (t->tx_buf)
		spi_ctlr_bit_mode_write(aicspi, (unsigned char *)t->tx_buf,
					t->len, t->speed_hz, bits_per_word);
	if (t->rx_buf)
		spi_ctlr_bit_mode_read(aicspi, t->rx_buf, t->len, t->speed_hz,
				       bits_per_word);

	spi_finalize_current_transfer(ctlr);

	return 1; /* In progress */
}


static inline void spi_ctlr_set_clk(u32 spiclk, u32 mclk, void __iomem *base_addr)
{
	u32 val, cdr, div;

	/* SPI controller will divide freq into two halves, compensate it */
	mclk = mclk / 2;

	/*
	 * mclk: module source clock
	 * spiclk: expected spi working clock
	 *
	 * Need to calculate divider parameter to generate spiclk in spi
	 * controller
	 */
	cdr = spi_get_best_div_param(spiclk, mclk, &div);

	val = readl(base_addr + SPI_REG_CCR);
	if (cdr == 0) {
		val &= ~(CCR_BIT_CDR1_MSK | CCR_BIT_DRS);
		val |= (div << CCR_BIT_CDR1_OFF);
	} else {
		val &= ~CCR_BIT_CDR2_MSK;
		val |= (div | CCR_BIT_DRS);
	}

	writel(val, base_addr + SPI_REG_CCR);
}

static inline void spi_ctlr_start_xfer(void __iomem *base_addr)
{
	u32 val = readl(base_addr + SPI_REG_TCR);

	val |= TCR_BIT_XCH;
	writel(val, base_addr + SPI_REG_TCR);
}

static inline void spi_ctlr_enable_bus(void __iomem *base_addr)
{
	u32 val = readl(base_addr + SPI_REG_GCR);

	val |= GCR_BIT_EN;
	writel(val, base_addr + SPI_REG_GCR);
}

static inline void spi_ctlr_disable_bus(void __iomem *base_addr)
{
	u32 val = readl(base_addr + SPI_REG_GCR);

	val &= ~GCR_BIT_EN;
	writel(val, base_addr + SPI_REG_GCR);
}

static inline void spi_ctlr_set_master_mode(void __iomem *base_addr)
{
	u32 val = readl(base_addr + SPI_REG_GCR);

	val |= GCR_BIT_MODE;
	writel(val, base_addr + SPI_REG_GCR);
}

static inline void spi_ctlr_enable_tp(void __iomem *base_addr)
{
	u32 val = readl(base_addr + SPI_REG_GCR);

	val |= GCR_BIT_PAUSE;
	writel(val, base_addr + SPI_REG_GCR);
}

static inline void spi_ctlr_set_cs_level(struct aic_spi *aicspi, bool level)
{
	u32 reg_val = readl(aicspi->base_addr + SPI_REG_TCR);

	if (level)
		reg_val |= TCR_BIT_SS_LEVEL;
	else
		reg_val &= ~TCR_BIT_SS_LEVEL;

	writel(reg_val, aicspi->base_addr + SPI_REG_TCR);
}

static inline void spi_ctlr_set_cs_enable(struct aic_spi *aicspi, bool enable)
{
	u32 reg_val = readl(aicspi->base_addr + SPI_REG_TCR);
	bool high_active, level;

	high_active = !(reg_val & TCR_BIT_SPOL);
	if (high_active)
		level = enable;
	else
		level = !enable;

	if (level)
		reg_val |= TCR_BIT_SS_LEVEL;
	else
		reg_val &= ~TCR_BIT_SS_LEVEL;

	writel(reg_val, aicspi->base_addr + SPI_REG_TCR);
}

static inline void spi_ctlr_set_cs_pol(struct aic_spi *aicspi, bool high_active)
{
	u32 reg_val = readl(aicspi->base_addr + SPI_REG_TCR);

	if (high_active)
		reg_val &= ~TCR_BIT_SPOL;
	else
		reg_val |= TCR_BIT_SPOL;

	writel(reg_val, aicspi->base_addr + SPI_REG_TCR);
}

static inline void spi_ctlr_soft_reset(void __iomem *base_addr)
{
	u32 val = readl(base_addr + SPI_REG_GCR);
	int ret;

	val |= GCR_BIT_SRST;
	writel(val, base_addr + SPI_REG_GCR);

	/*
	 * SRST is self-clearing. Wait for it, otherwise the register writes
	 * that follow may land while the controller is still resetting --
	 * reset_fifo() in particular would be dropped.
	 */
	ret = read_poll_timeout(readl, val, !(val & GCR_BIT_SRST),
				0, AIC_SPI_POLL_TIMEOUT_US, false,
				base_addr + SPI_REG_GCR);
	WARN_ON_ONCE(ret);
}

static inline void spi_ctlr_irq_enable(u32 bitmap, void __iomem *base_addr)
{
	u32 val = readl(base_addr + SPI_REG_ICR);

	bitmap &= ICR_BIT_ALL_MSK;
	val |= bitmap;
	writel(val, base_addr + SPI_REG_ICR);
}

static inline void spi_ctlr_irq_disable(u32 bitmap, void __iomem *base_addr)
{
	u32 val = readl(base_addr + SPI_REG_ICR);

	bitmap &= ICR_BIT_ALL_MSK;
	val &= ~bitmap;
	writel(val, base_addr + SPI_REG_ICR);
}

static inline void spi_ctlr_dma_tx_enable(void __iomem *base_addr)
{
	u32 val = readl(base_addr + SPI_REG_FCR);

	val |= FCR_BIT_TX_DMA_EN;
	writel(val, base_addr + SPI_REG_FCR);
}

static inline void spi_ctlr_dma_rx_enable(void __iomem *base_addr)
{
	u32 val = readl(base_addr + SPI_REG_FCR);

	val |= FCR_BIT_RX_DMA_EN;
	writel(val, base_addr + SPI_REG_FCR);
}

static inline void spi_ctlr_gpdma_word_enable(void __iomem *base_addr)
{
	u32 val = readl(base_addr + SPI_REG_FCR);

	val |= FCR_BIT_GPDMA_WORD_EN;
	writel(val, base_addr + SPI_REG_FCR);
}

static inline void spi_ctlr_idma_tx_enable(void __iomem *base_addr)
{
	u32 val;

	/* Clear FCR DMA enable bits to avoid GPDMA interference */
	val = readl(base_addr + SPI_REG_FCR);
	val &= ~(FCR_BIT_TX_DMA_EN | FCR_BIT_RX_DMA_EN);
	writel(val, base_addr + SPI_REG_FCR);

	val = readl(base_addr + SPI_REG_GCR);
	val |= GCR_BIT_TXIDMA_EN;
	writel(val, base_addr + SPI_REG_GCR);
}

static inline void spi_ctlr_idma_rx_enable(void __iomem *base_addr)
{
	u32 val;

	/* Clear FCR DMA enable bits to avoid GPDMA interference */
	val = readl(base_addr + SPI_REG_FCR);
	val &= ~(FCR_BIT_TX_DMA_EN | FCR_BIT_RX_DMA_EN);
	writel(val, base_addr + SPI_REG_FCR);

	val = readl(base_addr + SPI_REG_GCR);
	val |= GCR_BIT_RXIDMA_EN;
	writel(val, base_addr + SPI_REG_GCR);
}

static inline void spi_ctlr_idma_disable(void __iomem *base_addr)
{
	u32 val = readl(base_addr + SPI_REG_GCR);
	val &= ~(GCR_BIT_TXIDMA_EN | GCR_BIT_RXIDMA_EN);
	writel(val, base_addr + SPI_REG_GCR);
}

static inline void spi_ctlr_idma_set_rx_cfg(void __iomem *base_addr,
					    dma_addr_t addr, u32 len)
{
	writel(len, base_addr + SPI_REG_IDMA_RXLEN);
	writel(addr, base_addr + SPI_REG_IDMA_RXADDR);
}

static inline void spi_ctlr_idma_set_tx_cfg(void __iomem *base_addr,
					    dma_addr_t addr, u32 len)
{
	writel(len, base_addr + SPI_REG_IDMA_TXLEN);
	writel(addr, base_addr + SPI_REG_IDMA_TXADDR);
}

static inline void spi_ctlr_idma_set_btcfg(void __iomem *base_addr, u32 btcfg)
{
	writel(btcfg, base_addr + SPI_REG_IDMA_BTCFG);
}

static inline void spi_ctlr_dma_irq_disable(u32 bitmap, void __iomem *base_addr)
{
	u32 val = readl(base_addr + SPI_REG_FCR);

	bitmap &= FCR_BIT_DMA_EN_MSK;
	val &= ~bitmap;
	writel(val, base_addr + SPI_REG_FCR);
}

static inline u32 spi_ctlr_pending_irq_query(void __iomem *base_addr)
{
	return (ISR_BIT_ALL_MSK & readl(base_addr + SPI_REG_ISR));
}

static inline void spi_ctlr_pending_irq_clr(u32 pending_bit,
					    void __iomem *base_addr)
{
	pending_bit &= ISR_BIT_ALL_MSK;
	writel(pending_bit, base_addr + SPI_REG_ISR);
}

static inline u32 spi_ctlr_txfifo_query(void __iomem *base_addr)
{
	u32 val = (FSR_BIT_TX_CNT_MSK & readl(base_addr + SPI_REG_FSR));

	val >>= FSR_BIT_TXCNT_OFF;
	return val;
}

static inline u32 spi_ctlr_rxfifo_query(void __iomem *base_addr)
{
	u32 val = (FSR_BIT_RX_CNT_MSK & readl(base_addr + SPI_REG_FSR));

	val >>= FSR_BIT_RXCNT_OFF;
	return val;
}

static inline void spi_ctlr_reset_fifo(void __iomem *base_addr)
{
	u32 val = readl(base_addr + SPI_REG_FCR);
	int ret;

	val |= (FCR_BIT_RX_RST | FCR_BIT_TX_RST);

	/* Set the trigger level of RxFIFO/TxFIFO. */
	val &= ~(FCR_BIT_RX_LEVEL_MSK | FCR_BIT_TX_LEVEL_MSK);
	val |= (0x20 << 16) | 0x20;
	writel(val, base_addr + SPI_REG_FCR);

	ret = read_poll_timeout(readl, val,
				!(val & (FCR_BIT_RX_RST | FCR_BIT_TX_RST)),
				0, AIC_SPI_POLL_TIMEOUT_US, false,
				base_addr + SPI_REG_FCR);
	WARN_ON_ONCE(ret);
}

static inline void spi_ctlr_set_xfer_cnt(void __iomem *base_addr, u32 tx_len,
				  u32 rx_len, u32 single_len, u32 dummy_cnt)
{
	u32 val = readl(base_addr + SPI_REG_BCR);

	/* Total transfer length */
	val &= ~BCR_BIT_CNT_MSK;
	val |= (BCR_BIT_CNT_MSK & (tx_len + rx_len + dummy_cnt));
	writel(val, base_addr + SPI_REG_BCR);

	/* Total send data length */
	val = readl(base_addr + SPI_REG_MTC);
	val &= ~MTC_BIT_CNT_MSK;
	val |= (MTC_BIT_CNT_MSK & tx_len);
	writel(val, base_addr + SPI_REG_MTC);

	/*
	 * Special configuration:
	 * # Data length need to send in single mode
	 *   - If the transfer is already single mode, the STC length should be
	 *     the same with total send data length
	 *   - If the transfer is DUAL/QUAD mode, the STC specifies the length
	 *     that need to send out in single mode, usually for cmd,addr,...
	 * # Dummy count for DUAL/QUAD mode
	 *   - DBC specifies how many dummy burst should be sent before receive
	 *     data in DUAL/QUAD mode
	 */
	val = readl(base_addr + SPI_REG_BCC);
	val &= ~BCC_BIT_STC_MSK;
	val |= (BCC_BIT_STC_MSK & single_len);
	val &= ~BCC_BIT_DBC_MSK;
	val |= (dummy_cnt << BCC_BIT_DBC_OFF) & BCC_BIT_DBC_MSK;
	writel(val, base_addr + SPI_REG_BCC);
}

static inline void spi_ctlr_set_ss_owner(void __iomem *base_addr,
					 bool soft_ctrl)
{
	u32 val = readl(base_addr + SPI_REG_TCR);

	if (soft_ctrl)
		val |= TCR_BIT_SS_OWNER;
	else
		val &= ~TCR_BIT_SS_OWNER;

	writel(val, base_addr + SPI_REG_TCR);
}

/*
 * Busy-wait for transfer completion. Only for the CPU-copy (FIFO) path.
 * The IDMA path leaves the CPU idle and must sleep instead, do not use this.
 *
 * Two preconditions the caller must respect:
 *  1) Use read_poll_timeout() rather than readl_poll_timeout_atomic(). The
 *     latter does not rely on timekeeping: with delay_us=0 it treats
 *     "nanoseconds" as "iterations" (decrements by 1 per loop), so 200ms
 *     becomes hundreds of millions of iterations, spinning for seconds with
 *     no real upper bound.
 *  2) The caller must have called irq_disable(ICR_BIT_ALL_MSK) first.
 *     spi_ctlr_pending_irq_clr() is write-1-to-clear and the ISR clears the
 *     ISR register on entry, so otherwise the done bit is never observed.
 */
static int aic_spi_poll_xfer_done(struct aic_spi *aicspi)
{
	void __iomem *base_addr = aicspi->base_addr;
	u32 status;

	if (read_poll_timeout(readl, status,
			      status & (ISR_BIT_TC | ISR_BIT_ERRS |
					ISR_BIT_IDMA_ERROR),
			      0, AIC_SPI_POLL_XFER_TIMEOUT_US, false,
			      base_addr + SPI_REG_ISR))
		return -ETIMEDOUT;

	if (status & (ISR_BIT_ERRS | ISR_BIT_IDMA_ERROR))
		return -EIO;

	return 0;
}

/*
 * Error cleanup for the mem path. The busy-wait path has no ISR to fall back
 * on, so it has to clean up by itself.
 *
 * Only what the mem path needs. Do not pull in the dmaengine_terminate_all()
 * calls and spi_ctlr_dma_irq_disable() from the ISR -- those belong to the
 * generic SPI path that uses the external GPDMA, so the ISR error branches
 * keep their own version and do not share this helper.
 *
 * Chip select stays under software control, so SS_OWNER is not touched here;
 * the caller releases CS at its out: label.
 */
static void aic_spi_err_cleanup(struct aic_spi *aicspi)
{
	void __iomem *base_addr = aicspi->base_addr;

	spi_ctlr_idma_disable(base_addr);
	spi_ctlr_irq_disable(ICR_BIT_XFER_MSK, base_addr);
	spi_ctlr_soft_reset(base_addr);
	spi_ctlr_reset_fifo(base_addr);
}

static inline void spi_ctlr_set_receive_all_burst(void __iomem *base_addr)
{
	u32 val = readl(base_addr + SPI_REG_TCR);

	val &= ~TCR_BIT_DHB;
	writel(val, base_addr + SPI_REG_TCR);
}

static inline void spi_ctlr_dual_disable(void __iomem *base_addr)
{
	u32 val = readl(base_addr + SPI_REG_BCC);

	val &= ~BCC_BIT_DUAL_MODE;
	writel(val, base_addr + SPI_REG_BCC);
}

static inline void spi_ctlr_dual_enable(void __iomem *base_addr)
{
	u32 val = readl(base_addr + SPI_REG_BCC);

	val |= BCC_BIT_DUAL_MODE;
	writel(val, base_addr + SPI_REG_BCC);
}

static inline void spi_ctlr_quad_disable(void __iomem *base_addr)
{
	u32 val = readl(base_addr + SPI_REG_BCC);

	val &= ~BCC_BIT_QUAD_MODE;
	writel(val, base_addr + SPI_REG_BCC);
}

static inline void spi_ctlr_set_tx_delay_mode(void __iomem *base_addr, u32 data_dly, u32 clk_dly)
{
	u32 val = readl(base_addr + SPI_REG_PCR);
	val &= ~PCR_BIT_TX_EN_MSK;

	if (data_dly != 0)
		val |= (PCR_BIT_TX_PHASE_MSK);
	else
		val &= ~(PCR_BIT_TX_PHASE_MSK);
	val |= PCR_BIT_TX_CLK_VAL(clk_dly);
	writel(val, base_addr + SPI_REG_PCR);
}

static inline void spi_ctlr_set_rx_delay_mode(void __iomem *base_addr, int mode)
{
	u32 val = readl(base_addr + SPI_REG_PCR);
	val &= ~PCR_BIT_RX_EN_MSK;
	val &= ~PCR_BIT_RX_PHASE_MSK;
	val |= PCR_BIT_RX_PHASE_VAL(mode);
	writel(val, base_addr + SPI_REG_PCR);
}

static inline void spi_ctlr_quad_enable(void __iomem  *base_addr)
{
	u32 val = readl(base_addr + SPI_REG_BCC);

	val |= BCC_BIT_QUAD_MODE;
	writel(val, base_addr + SPI_REG_BCC);
}

static inline void spi_ctlr_set_dtr_mode(void __iomem *base_addr,
					 bool enable, u32 dummy_cnt,
					 const struct aic_qspi_caps *caps)
{
	u32 val;

	if (!caps->has_dtr)
		return;

	val = readl(base_addr + SPI_REG_MISC);

	val &= ~MISC_BIT_DTR_CFG_MSK;
	if (enable) {
		if (dummy_cnt > 0xf)
			dummy_cnt = 0xf;

		val |= MISC_BIT_DTR_EN_MSK;
		val |= (dummy_cnt << MISC_BIT_DTR_DUMMY_OFF) &
		       MISC_BIT_DTR_DUMMY_MSK;
	} else {
		val &= ~MISC_BIT_DTR_EN_MSK;
	}

	writel(val, base_addr + SPI_REG_MISC);
}

static inline void spi_ctlr_set_dtr_sdr(void __iomem *base_addr,
	u8 sdr_tx, const struct aic_qspi_caps *caps)
{
	u32 val;

	if (!caps->has_dtr)
		return;

	val = readl(base_addr + SPI_REG_MISC);

	val &= ~MISC_BIT_DTR_SDR_MSK;
	val |= (sdr_tx << MISC_BIT_DTR_SDR_OFF) & MISC_BIT_DTR_SDR_MSK;

	writel(val, base_addr + SPI_REG_MISC);
}

static inline void spi_ctlr_set_dtr_dlyc(void __iomem *base_addr,
				u32 tx_dly_chain, u32 rx_dly_chain,
				const struct aic_qspi_caps *caps)
{
	u32 val;

	if (!caps->has_dtr)
		return;

	val = readl(base_addr + SPI_REG_DDC);

	val &= ~(DDC_BIT_TX_DLY_CHAIN_MSK | DDC_BIT_RX_DLY_CHAIN_MSK);
	val |= (rx_dly_chain << DDC_BIT_RX_DLY_CHAIN_OFF) & DDC_BIT_RX_DLY_CHAIN_MSK;
	val |= (tx_dly_chain << DDC_BIT_TX_DLY_CHAIN_OFF) & DDC_BIT_TX_DLY_CHAIN_MSK;
	val |= DDC_BIT_RX_DLY_CHAIN_EN_MSK;
	val |= DDC_BIT_TX_DLY_CHAIN_EN_MSK;

	writel(val, base_addr + SPI_REG_DDC);
}

static inline void spi_ctlr_set_opi_mode(void __iomem *base_addr,
					 bool enable, bool dqs, u32 dummy_cnt,
					 const struct aic_qspi_caps *caps)
{
	u32 val;

	if (!caps->has_opi)
		return;

	val = readl(base_addr + SPI_REG_OPI);

	val &= ~(OPIC_BIT_OPI_EN_MSK | OPIC_BIT_DQS_EN_MSK |
		 OPIC_BIT_DQS_DLY_EN_MSK | OPIC_BIT_DUMMY_CNT_MSK);

	if (enable) {
		if (dummy_cnt > 0xff)
			dummy_cnt = 0xff;

		val |= OPIC_BIT_OPI_EN_MSK;
		if (dqs)
			val |= OPIC_BIT_DQS_EN_MSK;
		val |= (dummy_cnt << OPIC_BIT_DUMMY_CNT_OFF) &
		       OPIC_BIT_DUMMY_CNT_MSK;
	}

	writel(val, base_addr + SPI_REG_OPI);
}

static u32 aic_spi_mem_dummy_cycles(const struct spi_mem_op *op)
{
	u32 dummy_cycles;
	if (!op->dummy.nbytes)
		return 0;
	if (!op->dummy.buswidth)
		return 0;
	dummy_cycles = op->dummy.nbytes * 8 / op->dummy.buswidth;
	if (op->dummy.dtr)
		dummy_cycles /= 2;
	return dummy_cycles;
}

static u32 aic_spi_mem_op_speed_hz(struct spi_mem *mem,
				   const struct spi_mem_op *op)
{
	u32 speed_hz = mem->spi->max_speed_hz;
	if (op->max_freq && (!speed_hz || op->max_freq < speed_hz))
		speed_hz = op->max_freq;
	return speed_hz ? speed_hz : SPI_MAX_FREQUENCY;
}

static int spi_regulator_request(struct aic_spi_platform_data *pdata)
{
	struct regulator *regu = NULL;

	if (pdata->regulator != NULL)
		return 0;

	/* Consider "n*" as nocare. Support "none", "nocare", "null", "" etc. */
	if ((pdata->regulator_id[0] == 'n') || (pdata->regulator_id[0] == 0))
		return 0;

	regu = regulator_get(NULL, pdata->regulator_id);
	if (IS_ERR(regu))
		return -1;
	pdata->regulator = regu;
	return 0;
}

static void spi_regulator_release(struct aic_spi_platform_data *pdata)
{
	if (pdata->regulator == NULL)
		return;

	regulator_put(pdata->regulator);
	pdata->regulator = NULL;
}

static int spi_regulator_enable(struct aic_spi_platform_data *pdata)
{
	if (pdata->regulator == NULL)
		return 0;

	if (regulator_enable(pdata->regulator) != 0)
		return -1;
	return 0;
}

static int spi_regulator_disable(struct aic_spi_platform_data *pdata)
{
	if (pdata->regulator == NULL)
		return 0;

	if (regulator_disable(pdata->regulator) != 0)
		return -1;
	return 0;
}

static void aic_spi_dma_cb_rx(void *data)
{
	struct aic_spi *aicspi = (struct aic_spi *)data;

	spi_ctlr_dma_irq_disable(FCR_BIT_RX_DMA_EN, aicspi->base_addr);
	spi_finalize_current_transfer(aicspi->ctlr);
}

static void aic_spi_dma_cb_tx(void *data)
{
	struct aic_spi *aicspi = (struct aic_spi *)data;

	if (!aicspi)
		pr_err("aic_spi: dma tx callback with null data\n");
}

static int aic_spi_dma_rx_cfg(struct aic_spi *aicspi, struct scatterlist *sgl,
			      unsigned int sg_len)
{
	struct dma_async_tx_descriptor *dma_desc = NULL;
	struct dma_slave_config dma_conf = {0};

	spi_ctlr_gpdma_word_enable(aicspi->base_addr);

	dma_conf.direction = DMA_DEV_TO_MEM;
	dma_conf.src_addr = aicspi->dma_addr_rx;

	dma_conf.src_addr_width = DMA_SLAVE_BUSWIDTH_4_BYTES;
	dma_conf.dst_addr_width = DMA_SLAVE_BUSWIDTH_16_BYTES;
	dma_conf.src_maxburst = 8;
	dma_conf.dst_maxburst = 16;

	dmaengine_slave_config(aicspi->dma_rx, &dma_conf);

	dma_desc = dmaengine_prep_slave_sg(aicspi->dma_rx, sgl, sg_len,
					   dma_conf.direction,
					   DMA_PREP_INTERRUPT | DMA_CTRL_ACK);
	if (!dma_desc) {
		dev_err(aicspi->dev, "spi-%d prepare slave sg failed.\n",
			aicspi->ctlr->bus_num);
		return -EINVAL;
	}

	dma_desc->callback = aic_spi_dma_cb_rx;
	dma_desc->callback_param = (void *)aicspi;
	dmaengine_submit(dma_desc);

	return 0;
}

static int aic_spi_dma_tx_cfg(struct aic_spi *aicspi, struct scatterlist *sgl,
			      unsigned int sg_len)
{
	struct dma_async_tx_descriptor *dma_desc = NULL;
	struct dma_slave_config dma_conf = {0};

	dma_conf.direction = DMA_MEM_TO_DEV;
	dma_conf.dst_addr = aicspi->dma_addr_tx;

	dma_conf.src_addr_width = DMA_SLAVE_BUSWIDTH_16_BYTES;
	dma_conf.dst_addr_width = DMA_SLAVE_BUSWIDTH_4_BYTES;
	dma_conf.src_maxburst = 16;
	dma_conf.dst_maxburst = 8;

	dmaengine_slave_config(aicspi->dma_tx, &dma_conf);

	dma_desc = dmaengine_prep_slave_sg(aicspi->dma_tx, sgl, sg_len,
					   dma_conf.direction,
					   DMA_PREP_INTERRUPT | DMA_CTRL_ACK);
	if (!dma_desc) {
		dev_err(aicspi->dev, "spi-%d prepare slave sg failed.\n",
			aicspi->ctlr->bus_num);
		return -EINVAL;
	}

	dma_desc->callback = aic_spi_dma_cb_tx;
	dma_desc->callback_param = (void *)aicspi;
	dmaengine_submit(dma_desc);

	return 0;
}

static int spi_ctlr_cfg_single(struct aic_spi *aicspi, struct spi_transfer *t)
{
	unsigned long flags = 0;

	pr_debug("%s, xfer len %d\n", __func__, t->len);
	spin_lock_irqsave(&aicspi->lock, flags);
	spi_ctlr_dual_disable(aicspi->base_addr);
	spi_ctlr_quad_disable(aicspi->base_addr);
	if (t->tx_buf && t->rx_buf) {
		/* full duplex */
		spi_ctlr_set_receive_all_burst(aicspi->base_addr);
		spi_ctlr_set_xfer_cnt(aicspi->base_addr, t->len, 0, t->len, 0);
		aicspi->mode_type = SINGLE_FULL_DUPLEX_RX_TX;
	} else if (t->tx_buf) {
		/* half duplex transmit(single mode) */
		spi_ctlr_set_xfer_cnt(aicspi->base_addr, t->len, 0, t->len, 0);
		aicspi->mode_type = SINGLE_HALF_DUPLEX_TX;
	} else if (t->rx_buf) {
		/* half duplex receive(single mode) */
		spi_ctlr_set_xfer_cnt(aicspi->base_addr, 0, t->len, 0, 0);
		aicspi->mode_type = SINGLE_HALF_DUPLEX_RX;
	}
	spin_unlock_irqrestore(&aicspi->lock, flags);

	return 0;
}

static int spi_ctlr_cfg_dual(struct aic_spi *aicspi, struct spi_transfer *t)
{
	unsigned long flags = 0;

	pr_debug("%s, xfer len %d\n", __func__, t->len);
	spin_lock_irqsave(&aicspi->lock, flags);
	spi_ctlr_dual_enable(aicspi->base_addr);
	if (t->tx_buf) {
		spi_ctlr_set_xfer_cnt(aicspi->base_addr, t->len, 0, 0, 0);
		aicspi->mode_type = DUAL_HALF_DUPLEX_TX;
	} else if (t->rx_buf) {
		spi_ctlr_set_xfer_cnt(aicspi->base_addr, 0, t->len, 0, 0);
		aicspi->mode_type = DUAL_HALF_DUPLEX_RX;
	}
	spin_unlock_irqrestore(&aicspi->lock, flags);

	return 0;
}

static int spi_ctlr_cfg_quad(struct aic_spi *aicspi, struct spi_transfer *t)
{
	unsigned long flags = 0;

	pr_debug("%s, xfer len %d\n", __func__, t->len);
	spin_lock_irqsave(&aicspi->lock, flags);
	spi_ctlr_quad_enable(aicspi->base_addr);
	if (t->tx_buf) {
		spi_ctlr_set_xfer_cnt(aicspi->base_addr, t->len, 0, 0, 0);
		aicspi->mode_type = QUAD_HALF_DUPLEX_TX;
	} else if (t->rx_buf) {
		spi_ctlr_set_xfer_cnt(aicspi->base_addr, 0, t->len, 0, 0);
		aicspi->mode_type = QUAD_HALF_DUPLEX_RX;
	}
	spin_unlock_irqrestore(&aicspi->lock, flags);

	return 0;
}

static void spi_ctlr_set_rx_delay(struct aic_spi *aicspi, u32 speed_hz)
{
	void __iomem *base_addr = aicspi->base_addr;
	int rxdlymode = RX_SAMP_DLY_NONE;

	if (aicspi->rx_samp_dly == RX_SAMP_DLY_AUTO) {
		if (speed_hz <= 24000000)
			rxdlymode = RX_SAMP_DLY_NONE;
		else if (speed_hz <= 48000000)
			rxdlymode = RX_SAMP_DLY_180;
		else
			rxdlymode = RX_SAMP_DLY_360;
	} else if (aicspi->rx_samp_dly < RX_SAMP_DLY_AUTO) {
		rxdlymode = aicspi->rx_samp_dly;
	} else {
		rxdlymode = RX_SAMP_DLY_360;
	}
	spi_ctlr_set_rx_delay_mode(base_addr, rxdlymode);
}

static int spi_ctlr_cfg_xfer(struct aic_spi *aicspi, struct spi_device *spi,
			     struct spi_transfer *t)
{
	void __iomem *base_addr = aicspi->base_addr;

	if (aicspi->mode_type != MODE_TYPE_NULL)
		return -EINVAL;

	/* DUPLEX_TX_RX mode, use TX setting */
	if (t->tx_buf) {
		if ((spi->mode & SPI_TX_DUAL) && (t->tx_nbits == 2))
			spi_ctlr_cfg_dual(aicspi, t);
		else if ((spi->mode & SPI_TX_QUAD) && (t->tx_nbits == 4))
			spi_ctlr_cfg_quad(aicspi, t);
		else
			spi_ctlr_cfg_single(aicspi, t);
	} else if (t->rx_buf) {
		if ((spi->mode & SPI_RX_DUAL) && (t->rx_nbits == 2))
			spi_ctlr_cfg_dual(aicspi, t);
		else if ((spi->mode & SPI_RX_QUAD) && (t->rx_nbits == 4))
			spi_ctlr_cfg_quad(aicspi, t);
		else
			spi_ctlr_cfg_single(aicspi, t);
	}
	spi_ctlr_set_rx_delay(aicspi, t->speed_hz);
	spi_ctlr_set_clk(t->speed_hz, clk_get_rate(aicspi->mclk), base_addr);
	return 0;
}

static int spi_ctlr_fifo_read(struct aic_spi *aicspi, unsigned char *rx_buf,
			      unsigned int rx_len)
{
	void __iomem *base_addr = aicspi->base_addr;
	unsigned int poll_time = 0x7ffffff;
	unsigned int dolen;

	while (rx_len) {
		dolen = spi_ctlr_rxfifo_query(base_addr);
		if (dolen == 0) {
			poll_time--;
			if (poll_time == 0)
				break;
			continue;
		}
		while (dolen) {
			*rx_buf++ = readb(base_addr + SPI_REG_RXDATA);
			--dolen;
			--rx_len;
		}
	}
	if (poll_time == 0) {
		dev_err(aicspi->dev, "cpu receive data time out!\n");
		return -1;
	}

	return 0;
}

static int spi_ctlr_fifo_write(struct aic_spi *aicspi,
			       const unsigned char *tx_buf, unsigned int tx_len)
{
	void __iomem *base_addr = aicspi->base_addr;
	unsigned int poll_time = 0x7ffffff;
	unsigned int dolen;
	unsigned long flags = 0;
	unsigned int fifo_len;

	spin_lock_irqsave(&aicspi->lock, flags);

	while (tx_len) {
		while (spi_ctlr_txfifo_query(base_addr) > (SPI_FIFO_DEPTH / 2))
			;
		fifo_len = SPI_FIFO_DEPTH - spi_ctlr_txfifo_query(base_addr);
		dolen = min(fifo_len, tx_len);
		while (dolen) {
			writeb(*tx_buf++, base_addr + SPI_REG_TXDATA);
			tx_len--;
			dolen--;
		}
	}

	spin_unlock_irqrestore(&aicspi->lock, flags);
	poll_time = 0x7ffffff;
	while (spi_ctlr_txfifo_query(base_addr) && (--poll_time > 0))
		;
	if (poll_time <= 0) {
		dev_err(aicspi->dev, "cpu transfer data time out!\n");
		return -1;
	}

	return 0;
}

static int aic_spi_dma_rx_start(struct aic_spi *aicspi, struct scatterlist *sgl,
				unsigned int sg_len)
{
	int ret = 0;

	spi_ctlr_dma_rx_enable(aicspi->base_addr);
	ret = aic_spi_dma_rx_cfg(aicspi, sgl, sg_len);
	if (ret < 0)
		return ret;
	dma_async_issue_pending(aicspi->dma_rx);

	return ret;
}

static int aic_spi_dma_tx_start(struct aic_spi *aicspi, struct scatterlist *sgl,
				unsigned int sg_len)
{
	int ret = 0;

	spi_ctlr_dma_tx_enable(aicspi->base_addr);
	ret = aic_spi_dma_tx_cfg(aicspi, sgl, sg_len);
	if (ret < 0)
		return ret;
	dma_async_issue_pending(aicspi->dma_tx);

	return ret;
}

static bool aic_spi_use_dma(struct aic_spi *aicspi, const void *tx_buf,
			    void *rx_buf, unsigned int len)
{

	/* Data length with DMA, should be 4 byte aligned. */
	if ((len <= SPI_FIFO_DEPTH) || (len % 4))
		return false;

	/* Buffers for DMA transactions must be 8 Byte aligned */
	if ((unsigned long)tx_buf % 8 != 0 || (unsigned long)rx_buf % 8 != 0)
		return false;

	if (!aicspi->dma_rx || !aicspi->dma_tx)
		return false;

	return true;
}
static bool aic_spi_can_dma(struct spi_controller *ctlr, struct spi_device *spi,
			    struct spi_transfer *t)
{
	struct aic_spi *aicspi = spi_controller_get_devdata(spi->master);

	return aic_spi_use_dma(aicspi, t->tx_buf, t->rx_buf, t->len);
}

static bool aic_spi_use_idma(struct aic_spi *aicspi, const void *buf,
			     unsigned int len)
{
	if (len <= SPI_FIFO_DEPTH)
		return false;

	if (len % 4)
		return false;

	if ((unsigned long)buf & 3)
		return false;

	return true;
}

static int spi_ctlr_fifo_fullduplex(struct aic_spi *aicspi,
				     const unsigned char *tx_buf,
				     unsigned char *rx_buf,
				     unsigned int len)
{
	void __iomem *base_addr = aicspi->base_addr;
	unsigned int i;
	int ret;
	u32 cnt;

	spi_ctlr_start_xfer(base_addr);

	for (i = 0; i < len; i++) {
		ret = read_poll_timeout(spi_ctlr_txfifo_query, cnt,
					cnt < SPI_FIFO_DEPTH,
					0, AIC_SPI_POLL_TIMEOUT_US, false,
					base_addr);
		if (ret < 0) {
			dev_err(aicspi->dev, "cpu send data time out!\n");
			return -ETIMEDOUT;
		}
		writeb(tx_buf[i], base_addr + SPI_REG_TXDATA);
		ret = read_poll_timeout(spi_ctlr_rxfifo_query, cnt, cnt > 0,
					0, AIC_SPI_POLL_TIMEOUT_US, false,
					base_addr);
		if (ret < 0) {
			dev_err(aicspi->dev, "cpu receive data time out!\n");
			return -ETIMEDOUT;
		}
		rx_buf[i] = readb(base_addr + SPI_REG_RXDATA);
	}

	return 0;
}

static int aic_spi_data_xfer(struct spi_device *spi, struct spi_transfer *t)
{
	struct aic_spi *aicspi = spi_controller_get_devdata(spi->master);
	void __iomem *base_addr = aicspi->base_addr;
	unsigned int len = t->len;

	switch (aicspi->mode_type) {
	case SINGLE_HALF_DUPLEX_RX:
	case DUAL_HALF_DUPLEX_RX:
	case QUAD_HALF_DUPLEX_RX:
	{
		if (aic_spi_use_dma(aicspi, t->tx_buf, t->rx_buf, len)) {
			dev_dbg(aicspi->dev, "rx -> by dma, len %d\n", len);
			spi_ctlr_irq_disable(ICR_BIT_TC, base_addr);
			aic_spi_dma_rx_start(aicspi, t->rx_sg.sgl, t->rx_sg.nents);
			spi_ctlr_start_xfer(base_addr);
		} else {
			dev_dbg(aicspi->dev, "rx -> by fifo, len %d\n", len);
			spi_ctlr_start_xfer(base_addr);
			spi_ctlr_fifo_read(aicspi, t->rx_buf, len);
		}
		break;
	}
	case SINGLE_HALF_DUPLEX_TX:
	case DUAL_HALF_DUPLEX_TX:
	case QUAD_HALF_DUPLEX_TX:
	{
		if (aic_spi_use_dma(aicspi, t->tx_buf, t->rx_buf, len)) {
			dev_dbg(aicspi->dev, "tx -> by dma, len %d\n", len);
			spi_ctlr_start_xfer(base_addr);
			aic_spi_dma_tx_start(aicspi, t->tx_sg.sgl, t->tx_sg.nents);
		} else {
			dev_dbg(aicspi->dev, "tx -> by fifo, len %d\n", len);
			spi_ctlr_start_xfer(base_addr);
			spi_ctlr_fifo_write(aicspi, t->tx_buf, len);
		}
		break;
	}
	case SINGLE_FULL_DUPLEX_RX_TX:
	{
		if (len == 0)
			return -EINVAL;
		if (aic_spi_use_dma(aicspi, t->tx_buf, t->rx_buf, len)) {
			dev_dbg(aicspi->dev, "rx and tx -> by dma\n");
			spi_ctlr_irq_disable(ICR_BIT_TC, base_addr);
			aic_spi_dma_tx_start(aicspi, t->tx_sg.sgl, t->tx_sg.nents);
			spi_ctlr_start_xfer(base_addr);
			aic_spi_dma_rx_start(aicspi, t->rx_sg.sgl, t->rx_sg.nents);
		} else {
			dev_dbg(aicspi->dev, "rx and tx -> by fifo\n");
			spi_ctlr_fifo_fullduplex(aicspi, t->tx_buf, t->rx_buf, len);
		}
		break;
	}
	default:
		return -1;
	}

	return 0;
}

static irqreturn_t aic_spi_handle_irq(int irq, void *dev_id)
{
	struct aic_spi *aicspi = (struct aic_spi *)dev_id;
	void __iomem *base_addr = aicspi->base_addr;
	unsigned int status = 0;
	unsigned long flags = 0;

	spin_lock_irqsave(&aicspi->lock, flags);
	status = spi_ctlr_pending_irq_query(base_addr);

	spi_ctlr_pending_irq_clr(status &
				 ~(ISR_BIT_RXIDMA_DONE | ISR_BIT_TXIDMA_DONE),
				 base_addr);
	dev_dbg(aicspi->dev, "spi-%d: irq status = %x\n", aicspi->ctlr->bus_num,
		status);

	/* master mode, Transfer Complete Interrupt */
	if (status & ISR_BIT_TC) {
		dev_dbg(aicspi->dev, "spi-%d: SPI TC comes\n",
			aicspi->ctlr->bus_num);
		spi_ctlr_irq_disable(ISR_BIT_TC | ISR_BIT_ERRS, base_addr);

		/* the callback of tx dma done is slower disable TF_DREQ_EN now */
		spi_ctlr_dma_irq_disable(FCR_BIT_TX_DMA_EN, aicspi->base_addr);

		spi_finalize_current_transfer(aicspi->ctlr);
		spin_unlock_irqrestore(&aicspi->lock, flags);
		return IRQ_HANDLED;
	} else if (status & (ISR_BIT_ERRS | ISR_BIT_IDMA_ERROR)) {
		dev_err(aicspi->dev, "spi-%d: SPI ERR 0x%x comes\n",
			aicspi->ctlr->bus_num, status);
		spi_ctlr_irq_disable(ISR_BIT_TC | ISR_BIT_ERRS, base_addr);
		/* Drop stale descriptors, or the next transfer re-reads them */
		if (aicspi->dma_rx)
			dmaengine_terminate_all(aicspi->dma_rx);
		if (aicspi->dma_tx)
			dmaengine_terminate_all(aicspi->dma_tx);
		spi_ctlr_dma_irq_disable(FCR_BIT_DMA_EN_MSK, base_addr);
		spi_ctlr_soft_reset(base_addr);
		spi_ctlr_reset_fifo(base_addr);
		spi_finalize_current_transfer(aicspi->ctlr);
		spin_unlock_irqrestore(&aicspi->lock, flags);
		return IRQ_HANDLED;
	}
	dev_dbg(aicspi->dev, "spi-%d: SPI interrupt comes\n",
		aicspi->ctlr->bus_num);
	spin_unlock_irqrestore(&aicspi->lock, flags);

	return IRQ_NONE;
}

static size_t aic_spi_max_transfer_size(struct spi_device *spi)
{
	return AIC_SPI_MAX_XFER_SIZE - 1;
}

static void aic_spi_handle_err(struct spi_controller *ctlr,
			       struct spi_message *msg)
{
	struct aic_spi *aicspi = spi_controller_get_devdata(ctlr);

	if (aicspi->dma_rx)
		dmaengine_terminate_all(aicspi->dma_rx);
	if (aicspi->dma_tx)
		dmaengine_terminate_all(aicspi->dma_tx);

	spi_ctlr_dma_irq_disable(FCR_BIT_DMA_EN_MSK, aicspi->base_addr);
	spi_ctlr_soft_reset(aicspi->base_addr);
	spi_ctlr_reset_fifo(aicspi->base_addr);
	aicspi->mode_type = MODE_TYPE_NULL;
}

static int aic_spi_byte_mode_transfer_one(struct spi_controller *ctlr,
					  struct spi_device *spi,
					  struct spi_transfer *t)
{
	struct aic_spi *aicspi = spi_controller_get_devdata(spi->controller);
	void __iomem *base_addr = aicspi->base_addr;
	u8 *tx_buf = (u8 *)t->tx_buf;
	u8 *rx_buf = (u8 *)t->rx_buf;

	dev_dbg(aicspi->dev,
		"spi-%d: begin transfer, txbuf 0x%lx, rxbuf 0x%lx, len %d\n",
		spi->controller->bus_num, (unsigned long)tx_buf,
		(unsigned long)rx_buf, t->len);

	if ((!t->tx_buf && !t->rx_buf) || !t->len) {
		dev_err(aicspi->dev, "invalid parameters\n");
		return -EINVAL;
	}

	spi_ctlr_pending_irq_clr(ISR_BIT_ALL_MSK, base_addr);
	spi_ctlr_dma_irq_disable(FCR_BIT_DMA_EN_MSK, base_addr);
	spi_ctlr_reset_fifo(base_addr);

	if (spi_ctlr_cfg_xfer(aicspi, spi, t)) {
		dev_err(aicspi->dev, "transfer configuration failed.\n");
		return -EINVAL;
	}

	/*
	 * External GPDMA moves the data on this path, so the transfer ends
	 * when the shifter finishes: TC, for both directions.
	 */
	aicspi->done_bit = ISR_BIT_TC;
	spi_ctlr_irq_enable(aicspi->done_bit | ICR_BIT_ERRS, base_addr);

	aic_spi_data_xfer(spi, t);

	if (aicspi->mode_type != MODE_TYPE_NULL)
		aicspi->mode_type = MODE_TYPE_NULL;

	return 1; /* In progress */
}

static int aic_spi_transfer_one(struct spi_controller *ctlr,
				struct spi_device *spi,
				struct spi_transfer *t)
{
	struct aic_spi *aicspi = spi_controller_get_devdata(spi->controller);

	if (aicspi->bit_mode)
		return aic_spi_bit_mode_transfer_one(ctlr, spi, t);
	else
		return aic_spi_byte_mode_transfer_one(ctlr, spi, t);
}

static void aic_spi_set_cs(struct spi_device *spi, bool high)
{
	struct aic_spi *aicspi = spi_controller_get_devdata(spi->controller);

	if (aicspi->bit_mode)
		spi_ctlr_bit_mode_set_cs_level(aicspi, high);
	else
		spi_ctlr_set_cs_level(aicspi, high);
}

static int aic_spi_setup(struct spi_device *spi)
{
	struct aic_spi *aicspi = spi_controller_get_devdata(spi->master);
	unsigned long flags;
	u32 val;

	aicspi->bit_mode = false;
	if (spi->bits_per_word != 8) {
		dev_dbg(aicspi->dev, "bits_per_word: %u != 8, work in bit mode\n", spi->bits_per_word);
		aicspi->bit_mode = true;
	}

	if (spi->max_speed_hz > SPI_MAX_FREQUENCY) {
		dev_err(aicspi->dev, "max_speed_hz is too large %d.\n",
			spi->max_speed_hz);
		return -EINVAL;
	}

	val = (spi->mode & (SPI_TX_DUAL | SPI_RX_DUAL));
	if ((val > 0) && val != (SPI_TX_DUAL | SPI_RX_DUAL)) {
		dev_warn(aicspi->dev, "TX RX bus width should be the same.\n");
	}

	val = (spi->mode & (SPI_TX_QUAD | SPI_RX_QUAD));
	if ((val > 0) && val != (SPI_TX_QUAD | SPI_RX_QUAD)) {
		dev_warn(aicspi->dev, "TX RX bus width should be the same.\n");
	}

	spin_lock_irqsave(&aicspi->lock, flags);

	if (aicspi->bit_mode) {
		spi_ctlr_set_work_mode(aicspi->base_addr,
				       (spi->mode & SPI_3WIRE) ?
				       BTC_BIT_WM_BIT_3WIRE :
				       BTC_BIT_WM_BIT_STD);
		/* set chip select number */
		spi_ctlr_bit_mode_set_cs_num(spi->chip_select,
					     aicspi->base_addr);
		/* bit mode doesn't go through spi_ctlr_cfg_tc, set 3-wire bits here */
		val = readl(aicspi->base_addr + SPI_REG_TCR);
		if (spi->mode & SPI_3WIRE)
			val |= TCR_BIT_3WIRE | TCR_3WIRE_DE_DIRECT;
		else
			val &= ~(TCR_BIT_3WIRE | TCR_3WIRE_DE_DIRECT);
		writel(val, aicspi->base_addr + SPI_REG_TCR);
		if (spi->mode & SPI_CS_HIGH)
			spi_ctlr_bit_mode_set_cs_pol(aicspi, true);
		else
			spi_ctlr_bit_mode_set_cs_pol(aicspi, false);
	} else {
		spi_ctlr_set_work_mode(aicspi->base_addr, BTC_BIT_WM_BYTE);
		spi_ctlr_cfg_tc(spi->mode, aicspi->base_addr);
		/* set chip select number */
		spi_ctlr_set_cs_num(spi->chip_select, aicspi->base_addr);
		if (spi->mode & SPI_CS_HIGH)
			spi_ctlr_set_cs_pol(aicspi, true);
		else
			spi_ctlr_set_cs_pol(aicspi, false);
	}
	spin_unlock_irqrestore(&aicspi->lock, flags);

	return 0;
}

static int aic_spi_clk_init(struct aic_spi *aicspi, u32 src_clk)
{
	long rate = 0;

	aicspi->mclk = of_clk_get(aicspi->dev->of_node, 0);
	if (IS_ERR_OR_NULL(aicspi->mclk)) {
		dev_err(aicspi->dev, "spi-%d Unable to acquire module clock\n",
			aicspi->ctlr->bus_num);
		return -1;
	}

	rate = clk_round_rate(aicspi->mclk, src_clk);
	if (clk_set_rate(aicspi->mclk, rate)) {
		dev_err(aicspi->dev, "spi-%d spi clk_set_rate failed\n",
			aicspi->ctlr->bus_num);
		return -1;
	}

	dev_dbg(aicspi->dev, "spi-%d mclk %u\n", aicspi->ctlr->bus_num,
		(unsigned int)clk_get_rate(aicspi->mclk));

	if (clk_prepare_enable(aicspi->mclk)) {
		dev_err(aicspi->dev, "spi-%d enable module clock failed.\n",
			aicspi->ctlr->bus_num);
		return -EBUSY;
	}

	return clk_get_rate(aicspi->mclk);
}

static int aic_spi_clk_exit(struct aic_spi *aicspi)
{
	if (IS_ERR_OR_NULL(aicspi->mclk)) {
		dev_err(aicspi->dev, "spi-%d SPI mclk handle is invalid.\n",
			aicspi->ctlr->bus_num);
		return -1;
	}

	clk_disable_unprepare(aicspi->mclk);
	clk_put(aicspi->mclk);
	aicspi->mclk = NULL;
	return 0;
}

static int aic_spi_hw_init(struct aic_spi *aicspi,
			   struct aic_spi_platform_data *pdata)
{
	void __iomem *base_addr = aicspi->base_addr;
	u32 src_clk = 0;
	int ret;

	if (spi_regulator_request(pdata) < 0) {
		dev_err(aicspi->dev, "spi-%d request regulator failed!\n",
			aicspi->ctlr->bus_num);
		return -1;
	}
	spi_regulator_enable(pdata);

	ret = of_property_read_u32(aicspi->dev->of_node, "spi-max-frequency",
				   &src_clk);
	if (ret) {
		dev_err(aicspi->dev, "spi-%d Get spi-max-frequency failed\n",
			aicspi->ctlr->bus_num);
		return -1;
	}

	src_clk = aic_spi_clk_init(aicspi, src_clk);
	if (src_clk < 0) {
		dev_err(aicspi->dev, "spi-%d aic_spi_clk_init(%s) failed.\n",
			aicspi->ctlr->bus_num, aicspi->dev_name);
		return -1;
	}

	if (IS_ERR_OR_NULL(aicspi->rst))
		aicspi->rst = devm_reset_control_get_exclusive(aicspi->dev, NULL);
	if (!IS_ERR(aicspi->rst)) {
		reset_control_assert(aicspi->rst);
		udelay(2);
		reset_control_deassert(aicspi->rst);
	}

	spi_ctlr_enable_bus(base_addr);
	spi_ctlr_set_cs_num(0, base_addr);
	spi_ctlr_set_master_mode(base_addr);
	spi_ctlr_set_clk(src_clk, clk_get_rate(aicspi->mclk), base_addr);
	spi_ctlr_cfg_tc(SPI_MODE_0, base_addr);
	spi_ctlr_set_tx_delay_mode(base_addr, aicspi->tx_data_dly, aicspi->tx_clk_dly);
	spi_ctlr_enable_tp(base_addr);
	spi_ctlr_set_ss_owner(base_addr, true);
	spi_ctlr_bit_mode_set_ss_owner(aicspi->base_addr, true);
	spi_ctlr_reset_fifo(base_addr);
	spi_ctlr_gpdma_word_enable(base_addr);

	return 0;
}

static int aic_spi_hw_exit(struct aic_spi *aicspi,
			   struct aic_spi_platform_data *pdata)
{
	spi_ctlr_disable_bus(aicspi->base_addr);
	aic_spi_clk_exit(aicspi);
	spi_regulator_disable(pdata);
	spi_regulator_release(pdata);

	return 0;
}

static ssize_t aic_spi_info_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	struct aic_spi_platform_data *pdata;
	struct platform_device *pdev;

	pdev = container_of(dev, struct platform_device, dev);
	pdata = dev->platform_data;

	return snprintf(buf, PAGE_SIZE,
			"pdev->id   = %d\n"
			"pdev->name = %s\n"
			"pdev->num_resources = %u\n"
			"pdev->resource.mem = [%pa, %pa]\n"
			"pdev->resource.irq = %pa\n"
			"pdev->dev.platform_data.cs_num    = %d\n"
			"pdev->dev.platform_data.regulator = 0x%p\n"
			"pdev->dev.platform_data.regulator_id = %s\n",
			pdev->id, pdev->name, pdev->num_resources,
			&pdev->resource[0].start, &pdev->resource[0].end,
			&pdev->resource[1].start, pdata->cs_num,
			pdata->regulator, pdata->regulator_id);
}
static struct device_attribute aic_spi_info_attr =
	__ATTR(info, 0444, aic_spi_info_show, NULL);

static ssize_t aic_spi_status_show(struct device *dev,
				   struct device_attribute *attr, char *buf)
{
	struct platform_device *pdev = to_platform_device(dev);
	struct spi_controller *ctlr;
	struct aic_spi *aicspi;
	char const *spi_mode[] = { "Single mode, half duplex read",
				   "Single mode, half duplex write",
				   "Single mode, full duplex read and write",
				   "Dual mode, half duplex read",
				   "Dual mode, half duplex write",
				   "Quad mode, half duplex read",
				   "Quad mode, half duplex write",
				   "Null" };

	ctlr = platform_get_drvdata(pdev);
	aicspi = spi_controller_get_devdata(ctlr);

	return snprintf(buf, PAGE_SIZE,
			"ctlr->bus_num = %u\n"
			"ctlr->num_chipselect = %u\n"
			"ctlr->dma_alignment  = %u\n"
			"ctlr->mode_bits = %u\n"
			"ctlr->flags = 0x%x, ->bus_lock_flag = 0x%x\n"
			"ctlr->busy = %d, ->running = %d, ->rt = %d\n"
			"aicspi->mode_type = %d [%s]\n"
			"aicspi->irq = %u [%s]\n"
			"aicspi->base_addr = 0x%lx, the SPI control register:\n"
			"[VER] 0x%02x = 0x%08x, [GCR] 0x%02x = 0x%08x\n"
			"[TCR] 0x%02x = 0x%08x, [ICR] 0x%02x = 0x%08x\n"
			"[ISR] 0x%02x = 0x%08x, [FCR] 0x%02x = 0x%08x\n"
			"[FSR] 0x%02x = 0x%08x, [WCR] 0x%02x = 0x%08x\n"
			"[CCR] 0x%02x = 0x%08x, [BCR] 0x%02x = 0x%08x\n"
			"[MTC] 0x%02x = 0x%08x, [BCC] 0x%02x = 0x%08x\n"
			"[DMA] 0x%02x = 0x%08x\n",
			ctlr->bus_num, ctlr->num_chipselect,
			ctlr->dma_alignment, ctlr->mode_bits, ctlr->flags,
			ctlr->bus_lock_flag, ctlr->busy, ctlr->running,
			ctlr->rt, aicspi->mode_type,
			spi_mode[aicspi->mode_type], aicspi->irq,
			aicspi->dev_name, (unsigned long)aicspi->base_addr,
			SPI_REG_VER, readl(aicspi->base_addr + SPI_REG_VER),
			SPI_REG_GCR, readl(aicspi->base_addr + SPI_REG_GCR),
			SPI_REG_TCR, readl(aicspi->base_addr + SPI_REG_TCR),
			SPI_REG_ICR, readl(aicspi->base_addr + SPI_REG_ICR),
			SPI_REG_ISR, readl(aicspi->base_addr + SPI_REG_ISR),

			SPI_REG_FCR, readl(aicspi->base_addr + SPI_REG_FCR),
			SPI_REG_FSR, readl(aicspi->base_addr + SPI_REG_FSR),
			SPI_REG_WCR, readl(aicspi->base_addr + SPI_REG_WCR),
			SPI_REG_CCR, readl(aicspi->base_addr + SPI_REG_CCR),
			SPI_REG_BCR, readl(aicspi->base_addr + SPI_REG_BCR),

			SPI_REG_MTC, readl(aicspi->base_addr + SPI_REG_MTC),
			SPI_REG_BCC, readl(aicspi->base_addr + SPI_REG_BCC),
			SPI_REG_DCR, readl(aicspi->base_addr + SPI_REG_DCR));
}

static struct device_attribute aic_spi_status_attr =
	__ATTR(status, 0444, aic_spi_status_show, NULL);

static void aic_spi_sysfs(struct platform_device *_pdev)
{
	device_create_file(&_pdev->dev, &aic_spi_info_attr);
	device_create_file(&_pdev->dev, &aic_spi_status_attr);
}

bool aic_spi_mem_supports_op(struct spi_mem *mem, const struct spi_mem_op *op)
{
	bool all_true, all_false;
	bool op_is_dtr, op_is_octal;
	size_t head_len, max_xfer_size;
	struct aic_spi *aicspi;
	u32 dummy_cycles;

#ifndef CONFIG_SPI_SUPPORT_QUADIO_ARTINCHIP
	if ((op->addr.buswidth == 4) && (op->dummy.buswidth == 4) &&
	    (op->data.buswidth == 4))
		return false;
#endif
	op_is_dtr = op->cmd.dtr || op->addr.dtr || op->dummy.dtr ||
		    op->data.dtr;
	op_is_octal = (op->cmd.buswidth == 8);

	if (op_is_dtr || op_is_octal) {
		aicspi = spi_controller_get_devdata(mem->spi->controller);
		/* Only SPI0 supports DTR and OPI modes */
		if (aicspi->id != 0)
			return false;
		if (op_is_dtr && !aicspi->caps->has_dtr)
			return false;
		if (op_is_octal && !aicspi->caps->has_opi)
			return false;
	}
	all_true = op->cmd.dtr &&
		   (!op->addr.nbytes || op->addr.dtr) &&
		   (!op->dummy.nbytes || op->dummy.dtr) &&
		   (!op->data.nbytes || op->data.dtr);
	all_false = !op->cmd.dtr && !op->addr.dtr && !op->dummy.dtr &&
		    !op->data.dtr;
	if (all_true) {
		if (op->cmd.buswidth != 8)
			return false;
		if (op->addr.nbytes && op->addr.buswidth != 8)
			return false;
		if (op->dummy.nbytes && op->dummy.buswidth != 8)
			return false;
		if (op->data.nbytes && op->data.buswidth != 8)
			return false;
	} else if (!all_false) {
		return false;
	}
	if (!spi_mem_default_supports_op(mem, op))
		return false;
	head_len = op->cmd.nbytes + op->addr.nbytes;
	if (head_len > AIC_SPI_MEM_OP_HEAD_MAX)
		return false;
	max_xfer_size = spi_max_transfer_size(mem->spi);
	if (head_len + op->dummy.nbytes > max_xfer_size)
		return false;
	if (op->data.nbytes > max_xfer_size - head_len - op->dummy.nbytes)
		return false;
	dummy_cycles = aic_spi_mem_dummy_cycles(op);
	if (op_is_dtr && dummy_cycles > 0xf)
		return false;
	if (op_is_octal && dummy_cycles > 0xff)
		return false;
	if (!op_is_octal && op->dummy.nbytes > 0xf)
		return false;

	return true;
}

static int aic_spi_mem_adjust_op_size(struct spi_mem *mem,
				      struct spi_mem_op *op)
{
	size_t max_xfer_size = spi_max_transfer_size(mem->spi);
	size_t head_len = op->cmd.nbytes + op->addr.nbytes + op->dummy.nbytes;
	if (op->cmd.nbytes + op->addr.nbytes > AIC_SPI_MEM_OP_HEAD_MAX)
		return -EOPNOTSUPP;
	if (head_len > max_xfer_size)
		return -EINVAL;
	if (op->data.nbytes > max_xfer_size - head_len)
		op->data.nbytes = max_xfer_size - head_len;
	if (op->data.dir != SPI_MEM_NO_DATA && !op->data.nbytes)
		return -EINVAL;
	return 0;
}

/*
 *       Standard SPI   Dual Output   Dual I/O   Quad Output   Quad I/O   QPI
 * cmd   1 bit          1 bit         1 bit      1 bit         1 bit      4 bit
 * addr  1 bit          1 bit         2 bit      1 bit         4 bit      4 bit
 * dummy 1 bit          1 bit         2 bit      1 bit         4 bit      4 bit
 * data  1 bit          2 bit         2 bit      4 bit         4 bit      4 bit
 */

static int aic_spi_mem_exec_op_opi(struct aic_spi *aicspi, void __iomem *base_addr,
				    struct spi_mem *mem,
				    const struct spi_mem_op *op)
{
	u32 head_len, tx_total, tx_dlen, rx_dlen;
	u32 dummy_cycles, speed_hz;
	u8 tx_head[AIC_SPI_MEM_OP_HEAD_MAX];
	const u8 *tx_buf;
	u8 *rx_buf;
	bool op_is_dtr;
	u8 sdr_tx = 0;
	int ret = 0, i;

	dummy_cycles = aic_spi_mem_dummy_cycles(op);
	speed_hz = aic_spi_mem_op_speed_hz(mem, op);

	if (op->cmd.nbytes == 2 && op->cmd.dtr)
		sdr_tx = 1;
	else
		sdr_tx = op->cmd.nbytes;

	head_len = sdr_tx + op->addr.nbytes;
	if (head_len > sizeof(tx_head))
		return -EOPNOTSUPP;

	tx_buf = NULL;
	tx_dlen = 0;
	rx_buf = NULL;
	rx_dlen = 0;
	if (op->data.dir == SPI_MEM_DATA_IN) {
		rx_buf = op->data.buf.in;
		rx_dlen = op->data.nbytes;
	} else {
		tx_buf = op->data.buf.out;
		tx_dlen = op->data.nbytes;
	}

	tx_total = head_len + tx_dlen;

	for (i = 0; i < sdr_tx; i++)
		tx_head[i] = op->cmd.opcode >>
			     (8 * (op->cmd.nbytes - i - 1));
	if (op->addr.nbytes) {
		for (i = 0; i < op->addr.nbytes; i++)
			tx_head[sdr_tx + i] = op->addr.val >>
					(8 * (op->addr.nbytes - i - 1));
	}

	op_is_dtr = op->cmd.dtr || op->addr.dtr ||
		    op->dummy.dtr || op->data.dtr;

	spi_ctlr_dual_disable(base_addr);
	spi_ctlr_quad_disable(base_addr);
	spi_ctlr_set_xfer_cnt(base_addr, tx_total, rx_dlen, 0, 0);

	spi_ctlr_set_dtr_mode(base_addr, op_is_dtr, 0, aicspi->caps);
	spi_ctlr_set_opi_mode(base_addr, true, false,
			     dummy_cycles, aicspi->caps);
	if (op_is_dtr) {
		spi_ctlr_set_dtr_dlyc(base_addr,
				     aicspi->dtr_tx_dly_chain,
				     aicspi->dtr_rx_dly_chain,
				     aicspi->caps);
		spi_ctlr_set_dtr_sdr(base_addr, sdr_tx, aicspi->caps);
	}

	spi_ctlr_set_rx_delay(aicspi, speed_hz);
	spi_ctlr_set_clk(speed_hz, clk_get_rate(aicspi->mclk), base_addr);

	spi_ctlr_pending_irq_clr(ISR_BIT_ALL_MSK, base_addr);
	/*
	 * OPI is a pure FIFO path, the CPU is already copying the data,
	 * so just busy-wait, no interrupt needed.
	 */
	spi_ctlr_irq_disable(ICR_BIT_ALL_MSK, base_addr);
	spi_ctlr_reset_fifo(base_addr);
	spi_ctlr_set_cs_enable(aicspi, true);

	spi_ctlr_start_xfer(base_addr);
	if (head_len)
		spi_ctlr_fifo_write(aicspi, tx_head, head_len);
	if (tx_buf)
		spi_ctlr_fifo_write(aicspi, tx_buf, tx_dlen);
	if (rx_buf)
		spi_ctlr_fifo_read(aicspi, rx_buf, rx_dlen);

	/* pure FIFO path, busy-wait for TC */
	ret = aic_spi_poll_xfer_done(aicspi);
	if (ret) {
		dev_err(aicspi->dev,
			"poll xfer done failed (%d). len: %u\n",
			ret, op->data.nbytes);
		aic_spi_err_cleanup(aicspi);
	}

	spi_ctlr_set_cs_enable(aicspi, false);
	return ret;
}

static void aic_spi_dump_stuck_regs(struct aic_spi *aicspi)
{
	void __iomem *base_addr = aicspi->base_addr;

	dev_err(aicspi->dev,
		"  stuck regs: ISR=%#x ICR=%#x FSR=%#x GCR=%#x BCR=%#x\n",
		readl(base_addr + SPI_REG_ISR),
		readl(base_addr + SPI_REG_ICR),
		readl(base_addr + SPI_REG_FSR),
		readl(base_addr + SPI_REG_GCR),
		readl(base_addr + SPI_REG_BCR));
}

static int aic_spi_mem_wait_done(struct aic_spi *aicspi,
				 struct spi_mem *mem, unsigned int len)
{
	unsigned long long tmo = 8LL * len * MSEC_PER_SEC;

	do_div(tmo, mem->spi->max_speed_hz);
	tmo += tmo + 200;
	if (tmo > UINT_MAX)
		tmo = UINT_MAX;
	if (!wait_for_completion_timeout(&aicspi->ctlr->xfer_completion,
					 msecs_to_jiffies(tmo))) {
		if (readl(aicspi->base_addr + SPI_REG_ISR) & ISR_BIT_TC) {
			dev_warn_ratelimited(aicspi->dev,
					     "TC irq lost, transfer already done, self-heal\n");
			spi_ctlr_pending_irq_clr(ISR_BIT_TC,
						 aicspi->base_addr);
			return 0;
		}
		dev_err(aicspi->dev, "wait data xfer done timeout.len: %u, tmo: %llu\n",
			len, tmo);
		aic_spi_dump_stuck_regs(aicspi);
		return -ETIMEDOUT;
	}
	return 0;
}

static int spi_ctlr_wait_idma_done(struct aic_spi *aicspi, u32 isr_bit)
{
	void __iomem *base_addr = aicspi->base_addr;
	u32 val;
	int ret;

	ret = read_poll_timeout(readl, val, val & isr_bit, 1000,
				AIC_SPI_POLL_TIMEOUT_US, false,
				base_addr + SPI_REG_ISR);
	if (ret) {
		dev_err(aicspi->dev, "wait idma done timeout, bit %#x\n",
			isr_bit);
		aic_spi_dump_stuck_regs(aicspi);
		return -ETIMEDOUT;
	}
	return 0;
}

static int aic_spi_mem_exec_op(struct spi_mem *mem, const struct spi_mem_op *op)
{
	u32 head_len, head_dlen, tx_single, tx_dlen, rx_dlen;
	u8 tx_head[AIC_SPI_MEM_OP_HEAD_MAX], *rx_buf;
	void __iomem *base_addr;
	struct aic_spi *aicspi;
	const u8 *tx_buf;
	unsigned long mode;
	dma_addr_t idma_addr = 0;
	bool idma_active = false;
	int ret = 0, i;

	aicspi = spi_controller_get_devdata(mem->spi->controller);
	base_addr = aicspi->base_addr;

	/*
	 * OPI (Octal) mode requires a completely different transfer setup:
	 * DTR register configuration, sdr_tx handling, delay chain tuning.
	 * Branch off early so the standard path stays untouched.
	 */
	if (op->cmd.buswidth == 8)
		return aic_spi_mem_exec_op_opi(aicspi, base_addr, mem, op);

	head_len = op->cmd.nbytes + op->addr.nbytes;
	/* dummy is folded into the head transfer as real TX bytes */
	head_dlen = head_len + op->dummy.nbytes;
	if (head_dlen > AIC_SPI_MEM_OP_HEAD_MAX)
		return -ENOTSUPP;

	tx_buf = NULL;
	tx_dlen = 0;
	rx_buf = NULL;
	rx_dlen = 0;
	if (op->data.dir == SPI_MEM_DATA_IN) {
		rx_buf = op->data.buf.in;
		rx_dlen = op->data.nbytes;
	} else {
		tx_buf = op->data.buf.out;
		tx_dlen = op->data.nbytes;
	}

	if (op->cmd.nbytes)
		memcpy(tx_head, &op->cmd.opcode, op->cmd.nbytes);
	if (op->addr.nbytes) {
		for (i = 0; i < op->addr.nbytes; i++)
			tx_head[op->cmd.nbytes + i] = op->addr.val >>
				(8 * (op->addr.nbytes - i - 1));
	}
	/*
	 * DBC is never used (RTOS drv_qspi.c scheme): dummy bytes go out
	 * as real TX data. Data received while TX is still active is
	 * dropped by hardware (TCR DHB = 1).
	 */
	if (op->dummy.nbytes)
		memset(tx_head + head_len, 0, op->dummy.nbytes);

	if (op->cmd.buswidth == 4)
		mode = QPI_MODE;
	else if (op->addr.buswidth == 4)
		mode = QUAD_IO_MODE;
	else if (op->addr.buswidth == 2)
		mode = DUAL_IO_MODE;
	else if (op->data.buswidth == 4)
		mode = QUAD_OUTPUT_MODE;
	else if (op->data.buswidth == 2)
		mode = DUAL_OUTPUT_MODE;
	else
		mode = SINGLE_MODE;

#ifndef CONFIG_SPI_SUPPORT_QUADIO_ARTINCHIP
	if ((mode == QUAD_IO_MODE) || (mode == QPI_MODE))
		return -ENOTSUPP;
#endif

	spi_ctlr_set_rx_delay(aicspi, mem->spi->max_speed_hz);
	spi_ctlr_set_clk(mem->spi->max_speed_hz, clk_get_rate(aicspi->mclk),
			 base_addr);
	spi_ctlr_set_cs_enable(aicspi, true);

	/* Stage 1: cmd + addr + dummy, short CPU FIFO transfer */
	if (head_dlen) {
		switch (mode) {
		case QUAD_IO_MODE:
		case QPI_MODE:
			spi_ctlr_dual_disable(base_addr);
			spi_ctlr_quad_enable(base_addr);
			break;
		case DUAL_IO_MODE:
			spi_ctlr_quad_disable(base_addr);
			spi_ctlr_dual_enable(base_addr);
			break;
		default:
			spi_ctlr_dual_disable(base_addr);
			spi_ctlr_quad_disable(base_addr);
			break;
		}

		if (mode == QPI_MODE)
			tx_single = 0;
		else if ((mode == QUAD_IO_MODE) || (mode == DUAL_IO_MODE))
			tx_single = op->cmd.nbytes;
		else
			tx_single = head_dlen;
		spi_ctlr_set_xfer_cnt(base_addr, head_dlen, 0, tx_single, 0);

		spi_ctlr_pending_irq_clr(ISR_BIT_ALL_MSK, base_addr);
		reinit_completion(&aicspi->ctlr->xfer_completion);
		spi_ctlr_irq_enable(ICR_BIT_TC | ICR_BIT_ERRS, base_addr);
		spi_ctlr_reset_fifo(base_addr);

		spi_ctlr_start_xfer(base_addr);
		spi_ctlr_fifo_write(aicspi, tx_head, head_dlen);

		ret = aic_spi_mem_wait_done(aicspi, mem, head_dlen);
		if (ret)
			goto out;
	}

	/* Stage 2: data, IDMA when eligible, CPU FIFO otherwise */
	if (op->data.nbytes) {
		switch (mode) {
		case QPI_MODE:
		case QUAD_IO_MODE:
		case QUAD_OUTPUT_MODE:
			spi_ctlr_dual_disable(base_addr);
			spi_ctlr_quad_enable(base_addr);
			break;
		case DUAL_IO_MODE:
		case DUAL_OUTPUT_MODE:
			spi_ctlr_quad_disable(base_addr);
			spi_ctlr_dual_enable(base_addr);
			break;
		default:
			spi_ctlr_dual_disable(base_addr);
			spi_ctlr_quad_disable(base_addr);
			break;
		}

		tx_single = (mode == SINGLE_MODE) ? tx_dlen : 0;
		spi_ctlr_set_xfer_cnt(base_addr, tx_dlen, rx_dlen, tx_single, 0);

		spi_ctlr_pending_irq_clr(ISR_BIT_ALL_MSK, base_addr);
		reinit_completion(&aicspi->ctlr->xfer_completion);
		spi_ctlr_irq_enable(ICR_BIT_TC | ICR_BIT_ERRS, base_addr);
		spi_ctlr_reset_fifo(base_addr);

		if (rx_buf) {
			if (aic_spi_use_idma(aicspi, rx_buf, rx_dlen)) {
				idma_addr = dma_map_single(aicspi->dev, rx_buf,
							   rx_dlen,
							   DMA_FROM_DEVICE);
				if (dma_mapping_error(aicspi->dev, idma_addr)) {
					ret = -EIO;
					goto out;
				}
				idma_active = true;

				spi_ctlr_idma_set_rx_cfg(base_addr, idma_addr,
							 rx_dlen);
				spi_ctlr_idma_set_btcfg(base_addr,
							IDMA_BTCFG_BUS_WIDTH(4) |
							IDMA_BTCFG_AUTO_LEN |
							IDMA_BTCFG_RX_BURST(2));
				spi_ctlr_idma_rx_enable(base_addr);
				spi_ctlr_start_xfer(base_addr);

				ret = aic_spi_mem_wait_done(aicspi, mem,
							    rx_dlen);
				if (ret)
					goto out;
				ret = spi_ctlr_wait_idma_done(aicspi,
						      ISR_BIT_RXIDMA_DONE);
			} else {
				spi_ctlr_start_xfer(base_addr);
				spi_ctlr_fifo_read(aicspi, rx_buf, rx_dlen);
				ret = aic_spi_mem_wait_done(aicspi, mem, rx_dlen);
			}
		} else if (tx_buf) {
			if (aic_spi_use_idma(aicspi, tx_buf, tx_dlen)) {
				idma_addr = dma_map_single(aicspi->dev,
							   (void *)tx_buf,
							   tx_dlen,
							   DMA_TO_DEVICE);
				if (dma_mapping_error(aicspi->dev, idma_addr)) {
					ret = -EIO;
					goto out;
				}
				idma_active = true;

				spi_ctlr_idma_set_tx_cfg(base_addr, idma_addr,
							 tx_dlen);
				spi_ctlr_idma_set_btcfg(base_addr,
							IDMA_BTCFG_BUS_WIDTH(4) |
							IDMA_BTCFG_AUTO_LEN |
							IDMA_BTCFG_TX_BURST(2));
				spi_ctlr_idma_tx_enable(base_addr);
				spi_ctlr_start_xfer(base_addr);

				ret = aic_spi_mem_wait_done(aicspi, mem,
							    tx_dlen);
				/* TX IDMA finishes before TC (opposite of RX),
				 * so the TC wait above already guarantees it */
			} else {
				spi_ctlr_start_xfer(base_addr);
				spi_ctlr_fifo_write(aicspi, tx_buf, tx_dlen);
				ret = aic_spi_mem_wait_done(aicspi, mem, tx_dlen);
			}
		}
	}
out:
	if (idma_active) {
		spi_ctlr_idma_disable(base_addr);
		if (rx_buf)
			dma_unmap_single(aicspi->dev, idma_addr, rx_dlen,
					 DMA_FROM_DEVICE);
		else
			dma_unmap_single(aicspi->dev, idma_addr, tx_dlen,
					 DMA_TO_DEVICE);
	}

	spi_ctlr_set_cs_enable(aicspi, false);
	return ret;

}

static void aic_spi_release_dma(struct aic_spi *aicspi)
{
	if (aicspi->dma_rx)
		dma_release_channel(aicspi->dma_rx);
	if (aicspi->dma_tx)
		dma_release_channel(aicspi->dma_tx);
}

static const struct aic_qspi_caps aic_qspi_v20_caps = {
	.has_dtr  = false,
	.has_opi  = false,
	.has_disp = false,
};

static const struct aic_qspi_caps aic_qspi_v33_caps = {
	.has_dtr  = true,
	.has_opi  = false,
	.has_disp = true,
};

static const struct aic_qspi_caps aic_qspi_v34_caps = {
	.has_dtr  = true,
	.has_opi  = true,
	.has_disp = true,
};

static const struct spi_controller_mem_ops aic_spi_mem_ops = {
	.adjust_op_size = aic_spi_mem_adjust_op_size,
	.exec_op = aic_spi_mem_exec_op,
	.supports_op = aic_spi_mem_supports_op,
};
// mem_caps is now set dynamically in probe based on IP caps

static int aic_spi_probe(struct platform_device *pdev)
{
	struct device_node *np = pdev->dev.of_node;
	struct aic_spi_platform_data *pdata = NULL;
	struct spi_controller *ctlr;
	int ret = 0, err = 0, irq;
	struct resource	*mem_res;
	struct aic_spi *aicspi;
	u32 tx_data_dly = 0;
	u32 tx_clk_dly = 0;
	u32 num_cs = 0;
	u32 dly = 0;

	if (!np) {
		dev_err(&pdev->dev, "failed to get of_node\n");
		return -ENODEV;
	}

	pdev->id = of_alias_get_id(np, "spi");
	if (pdev->id < 0) {
		dev_err(&pdev->dev, "failed to get alias id\n");
		return -EINVAL;
	}

	pdata = kzalloc(sizeof(struct aic_spi_platform_data), GFP_KERNEL);
	if (!pdata)
		return -ENOMEM;
	pdev->dev.platform_data = pdata;

	mem_res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!mem_res) {
		dev_err(&pdev->dev, "unable to get spi iomem resource\n");
		ret = -ENXIO;
		goto err0;
	}

	irq = platform_get_irq(pdev, 0);
	if (irq < 0) {
		dev_err(&pdev->dev, "failed to get irq\n");
		ret = -ENXIO;
		goto err0;
	}

	err = of_property_read_u32(pdev->dev.of_node, "num-cs", &num_cs);
	if (err) {
		/* Only support 1 spi device on bus */
		pdata->cs_num = 1;
	} else {
		pdata->cs_num = num_cs;
	}

	ctlr = spi_alloc_master(&pdev->dev, sizeof(struct aic_spi));
	if (ctlr == NULL) {
		dev_err(&pdev->dev, "Unable to allocate SPI Master\n");
		ret = -ENOMEM;
		goto err0;
	}

	platform_set_drvdata(pdev, ctlr);
	aicspi = spi_controller_get_devdata(ctlr);
	memset(aicspi, 0, sizeof(struct aic_spi));

	aicspi->id  = pdev->id;
	aicspi->dev = &pdev->dev;
	aicspi->ctlr = ctlr;
	aicspi->irq = irq;

	aicspi->dma_rx = dma_request_slave_channel(aicspi->dev, "rx");
	if (!aicspi->dma_rx)
		dev_warn(aicspi->dev, "failed to request rx dma channel\n");
	else
		ctlr->dma_rx = aicspi->dma_rx;

	aicspi->dma_tx = dma_request_slave_channel(aicspi->dev, "tx");
	if (!aicspi->dma_tx)
		dev_warn(aicspi->dev, "failed to request tx dma channel\n");
	else
		ctlr->dma_tx = aicspi->dma_tx;

	device_property_read_u32(&pdev->dev, "aic,tx-data-dly", &tx_data_dly);
	aicspi->tx_data_dly = tx_data_dly;
	device_property_read_u32(&pdev->dev, "aic,tx-clk-dly", &tx_clk_dly);
	aicspi->tx_clk_dly = TX_CLK_DLY_NONE;
	if (tx_clk_dly) {
		switch (tx_clk_dly) {
		case 0:
			aicspi->tx_clk_dly = TX_CLK_DLY_NONE;
			break;
		case 90:
			aicspi->tx_clk_dly = TX_CLK_DLY_90;
			break;
		case 180:
			aicspi->tx_clk_dly = TX_CLK_DLY_180;
			break;
		case 270:
			aicspi->tx_clk_dly = TX_CLK_DLY_270;
			break;
		case 360:
			aicspi->tx_clk_dly = TX_CLK_DLY_360;
			break;

		default:
			aicspi->tx_clk_dly = TX_CLK_DLY_180;
			break;
		}
	}

	device_property_read_u32(&pdev->dev, "aic,rx-samp-dly", &dly);
	aicspi->rx_samp_dly = RX_SAMP_DLY_AUTO;
	if (dly != RX_SAMP_DLY_AUTO) {
		switch (dly) {
		case 0:
			aicspi->rx_samp_dly = RX_SAMP_DLY_NONE;
			break;
		case 90:
			aicspi->rx_samp_dly = RX_SAMP_DLY_90;
			break;
		case 180:
			aicspi->rx_samp_dly = RX_SAMP_DLY_180;
			break;
		case 270:
			aicspi->rx_samp_dly = RX_SAMP_DLY_270;
			break;
		case 360:
			aicspi->rx_samp_dly = RX_SAMP_DLY_360;
			break;
		case 450:
			aicspi->rx_samp_dly = RX_SAMP_DLY_450;
			break;
		case 540:
			aicspi->rx_samp_dly = RX_SAMP_DLY_540;
			break;
		case 630:
			aicspi->rx_samp_dly = RX_SAMP_DLY_630;
			break;
		case 720:
			aicspi->rx_samp_dly = RX_SAMP_DLY_720;
			break;
		case 810:
			aicspi->rx_samp_dly = RX_SAMP_DLY_810;
			break;
		case 900:
			aicspi->rx_samp_dly = RX_SAMP_DLY_900;
			break;
		case 990:
			aicspi->rx_samp_dly = RX_SAMP_DLY_990;
			break;
		case 1080:
			aicspi->rx_samp_dly = RX_SAMP_DLY_1080;
			break;

		default:
			aicspi->rx_samp_dly = RX_SAMP_DLY_AUTO;
			break;
		}
	}

	device_property_read_u32(&pdev->dev, "aic,dtr-tx-dly-chain",
				 &aicspi->dtr_tx_dly_chain);
	if (!aicspi->dtr_tx_dly_chain)
		aicspi->dtr_tx_dly_chain = 4;
	device_property_read_u32(&pdev->dev, "aic,dtr-rx-dly-chain",
				 &aicspi->dtr_rx_dly_chain);
	if (!aicspi->dtr_rx_dly_chain)
		aicspi->dtr_rx_dly_chain = 16;

	if (aicspi->dma_tx || aicspi->dma_rx)
		ctlr->can_dma = aic_spi_can_dma;
	aicspi->mode_type = MODE_TYPE_NULL;
	/* safe default until the first transfer arms its own done bit */
	aicspi->done_bit = ISR_BIT_TC;
	aicspi->caps = device_get_match_data(&pdev->dev);

	ctlr->dev.of_node = pdev->dev.of_node;
	ctlr->bus_num = pdev->id;
	ctlr->num_chipselect = pdata->cs_num;
	ctlr->setup = aic_spi_setup;
	ctlr->set_cs = aic_spi_set_cs;
	ctlr->handle_err = aic_spi_handle_err;
	ctlr->transfer_one = aic_spi_transfer_one;
	ctlr->mem_ops = &aic_spi_mem_ops;
	if (aicspi->caps->has_dtr && aicspi->id == 0) {
		static struct spi_controller_mem_caps aic_spi_mem_caps = {
			.dtr = true,
		};
		ctlr->mem_caps = &aic_spi_mem_caps;
	}
	ctlr->max_transfer_size = aic_spi_max_transfer_size;
	ctlr->mode_bits = SPI_CPOL | SPI_CPHA | SPI_CS_HIGH | SPI_LSB_FIRST |
			  SPI_TX_DUAL | SPI_TX_QUAD | SPI_TX_OCTAL |
			  SPI_RX_DUAL | SPI_RX_QUAD | SPI_RX_OCTAL |
			  SPI_3WIRE;

	if (request_mem_region(mem_res->start, resource_size(mem_res),
			       pdev->name) == NULL) {
		dev_err(&pdev->dev, "Req mem region failed\n");
		ret = -ENXIO;
		goto err1;
	}

	aicspi->base_addr = ioremap(mem_res->start, resource_size(mem_res));
	if (aicspi->base_addr == NULL) {
		dev_err(&pdev->dev, "unable to remap IO\n");
		ret = -ENXIO;
		goto err2;
	}

	spin_lock_init(&aicspi->lock);

	snprintf(aicspi->dev_name, sizeof(aicspi->dev_name),
		 AIC_SPI_DEV_NAME "%d", pdev->id);
	err = request_irq(aicspi->irq, aic_spi_handle_irq, 0, aicspi->dev_name,
			  aicspi);
	if (err) {
		dev_err(&pdev->dev, "request irq failed.\n");
		goto err3;
	}

	aicspi->dma_addr_rx = mem_res->start + SPI_REG_RXDATA;
	aicspi->dma_addr_tx = mem_res->start + SPI_REG_TXDATA;

	pdev->dev.init_name = aicspi->dev_name;

	ret = aic_spi_hw_init(aicspi, pdata);
	if (ret != 0) {
		dev_err(&pdev->dev, "spi hw init failed!\n");
		goto err4;
	}

	if (spi_register_controller(ctlr)) {
		dev_err(&pdev->dev, "cannot register spi controller\n");
		ret = -EBUSY;
		goto err5;
	}

	aic_spi_sysfs(pdev);

	dev_info(&pdev->dev, "spi-%d: driver probe done.\n", ctlr->bus_num);
	return 0;

err5:
	aic_spi_hw_exit(aicspi, pdata);
err4:
	free_irq(aicspi->irq, aicspi);
err3:
	iounmap(aicspi->base_addr);
err2:
	release_mem_region(mem_res->start, resource_size(mem_res));
err1:
	aic_spi_release_dma(aicspi);
	platform_set_drvdata(pdev, NULL);
	spi_controller_put(ctlr);
err0:
	kfree(pdata);

	return ret;
}

static int aic_spi_remove(struct platform_device *pdev)
{
	struct spi_controller *ctlr;
	struct resource	*mem_res;
	struct aic_spi *aicspi;

	ctlr = spi_controller_get(platform_get_drvdata(pdev));
	aicspi = spi_controller_get_devdata(ctlr);

	aic_spi_hw_exit(aicspi, pdev->dev.platform_data);
	free_irq(aicspi->irq, aicspi);
	device_remove_file(&pdev->dev, &aic_spi_info_attr);
	device_remove_file(&pdev->dev, &aic_spi_status_attr);
	spi_unregister_controller(ctlr);

	iounmap(aicspi->base_addr);
	mem_res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (mem_res != NULL)
		release_mem_region(mem_res->start, resource_size(mem_res));

	aic_spi_release_dma(aicspi);
	platform_set_drvdata(pdev, NULL);
	spi_controller_put(ctlr);
	kfree(pdev->dev.platform_data);

	return 0;
}

#ifdef CONFIG_PM
static int __maybe_unused aic_spi_resume(struct device *dev)
{
	struct spi_controller *controller;
	struct aic_spi *aicspi;

	controller = dev_get_drvdata(dev);
	aicspi = spi_controller_get_devdata(controller);

	clk_get_rate(aicspi->mclk);
	aic_spi_hw_init(aicspi, dev->platform_data);
	spi_controller_resume(controller);
	pinctrl_select_default_state(dev);

	return 0;
}

static int __maybe_unused aic_spi_suspend(struct device *dev)
{
	struct spi_controller *controller;
	struct aic_spi *aicspi;

	controller = dev_get_drvdata(dev);
	aicspi = spi_controller_get_devdata(controller);

	spi_controller_suspend(controller);
	clk_disable_unprepare(aicspi->mclk);
	reset_control_assert(aicspi->rst);
	pinctrl_pm_select_sleep_state(dev);

	return 0;
}


static const struct dev_pm_ops aic_spi_pm_ops = {
	.suspend_late = aic_spi_suspend,
	.resume_early = aic_spi_resume,
};
#endif

static const struct of_device_id aic_spi_match[] = {
	{ .compatible = "artinchip,aic-spi-v2.0", .data = &aic_qspi_v20_caps },
	{ .compatible = "artinchip,aic-spi-v3.3", .data = &aic_qspi_v33_caps },
	{ .compatible = "artinchip,aic-spi-v3.4", .data = &aic_qspi_v34_caps },
	{},
};
MODULE_DEVICE_TABLE(of, aic_spi_match);

static struct platform_driver aic_spi_driver = {
	.probe  = aic_spi_probe,
	.remove = aic_spi_remove,
	.driver = {
		.name           = AIC_SPI_DEV_NAME,
		.owner          = THIS_MODULE,
		.of_match_table = aic_spi_match,
#ifdef CONFIG_PM
		.pm             = &aic_spi_pm_ops,
#endif
	},
};

static int __init aic_spi_init(void)
{
	return platform_driver_register(&aic_spi_driver);
}

static void __exit aic_spi_exit(void)
{
	platform_driver_unregister(&aic_spi_driver);
}

module_init(aic_spi_init);
module_exit(aic_spi_exit);

MODULE_AUTHOR("Dehuang Wu");
MODULE_DESCRIPTION("ArtInChip SPI Bus Driver");
MODULE_ALIAS("platform:"AIC_SPI_DEV_NAME);
MODULE_LICENSE("GPL");
