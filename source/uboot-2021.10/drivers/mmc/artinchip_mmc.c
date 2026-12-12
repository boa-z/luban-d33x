// SPDX-License-Identifier: GPL-2.0+
/*
 * Copyright (C) 2020-2022 ArtInChip Technology Co., Ltd.
 * Authors: matteo <duanmt@artinchip.com>
 */

#include <bouncebuf.h>
#include <common.h>
#include <cpu_func.h>
#include <errno.h>
#include <malloc.h>
#include <memalign.h>
#include <mmc.h>
#include <wait_bit.h>
#include <power/regulator.h>
#include <clk.h>
#include <dm.h>
#include <dt-structs.h>
#include <reset.h>
#include <pwrseq.h>
#include <syscon.h>
#include <linux/err.h>
#include <dm/device_compat.h>

#include "artinchip_mmc.h"

#define PAGE_SIZE		4096
#define SDMC_TIMEOUT		10000

#define MSEC_PER_SEC		1000

#define CLOCK_MIN		400000	/*  400 kHz */
#define FIFO_MIN		8
#define FIFO_MAX		4096
#define SDMC_THRCTL		0x100
#define SDMC_CARDRDTHR_EN	BIT(0)
#define SDMC_CARDTHR_SHIFT	(16)
#define SDMC_CARDTHR_MASK	(0xfff << SDMC_CARDTHR_SHIFT)

#define DAT0_STATUS_OFS (9)
#define DAT0_STATUS_MSK (0x1 << DAT0_STATUS_OFS)

struct aic_sdmc_plat {
#if CONFIG_IS_ENABLED(OF_PLATDATA)
	struct dtd_artinchip_aic_sdmc dtplat;
#endif
	struct mmc_config cfg;
	struct mmc mmc;
};

struct aic_sdmc_priv {
	struct aic_sdmc host;
	struct clk clk;
	struct reset_ctl reset;
	int fifo_depth;
	bool fifo_mode;
	u32 f_max;
	u32 f_min;
};

static inline void sdmc_writel(struct aic_sdmc *host, int reg, u32 val)
{
	writel(val, host->ioaddr + reg);
}

static inline u32 sdmc_readl(struct aic_sdmc *host, int reg)
{
	return readl(host->ioaddr + reg);
}

static int aic_sdmc_idma_start(struct aic_sdmc *host, struct mmc_data *data,
			       struct bounce_buffer *bbstate)
{
	u32 size = data->blocksize * data->blocks;

	sdmc_writel(host, SDMC_IDMAINTEN, SDMC_IDMAC_INT_MASK);

	if (data->flags == MMC_DATA_READ)
		return bounce_buffer_start(bbstate, (void *)data->dest,
					   size, GEN_BB_WRITE);
	else
		return bounce_buffer_start(bbstate, (void *)data->src,
					   size, GEN_BB_READ);
}

static int aic_sdmc_idma_stop(struct aic_sdmc *host,
			      struct bounce_buffer *bbstate, u32 flag)
{
	u32 i, mask, ctrl, retry = SDMC_TIMEOUT;

	if (flag == MMC_DATA_READ)
		mask = SDMC_IDMAC_INT_RI;
	else
		mask = SDMC_IDMAC_INT_TI;

	for (i = 0; i < retry; i++) {
		ctrl = sdmc_readl(host, SDMC_IDMAST);
		if (mask & ctrl)
			break;
	}

	ctrl = sdmc_readl(host, SDMC_IDMAST);
	sdmc_writel(host, SDMC_IDMAST, ctrl);

	ctrl = sdmc_readl(host, SDMC_HCTRL1);
	ctrl &= ~(SDMC_HCTRL1_DMA_EN);
	sdmc_writel(host, SDMC_HCTRL1, ctrl);

	ctrl = sdmc_readl(host, SDMC_IDMAINTEN);
	ctrl &= ~(SDMC_INT_ALL);
	sdmc_writel(host, SDMC_IDMAINTEN, ctrl);
	bounce_buffer_stop(bbstate);

	if (i == retry) {
		pr_warn("%s() - %s interrupt timeout.\n", __func__,
			mask == SDMC_IDMAC_INT_RI ? "Rx" : "Tx");
		return -ETIMEDOUT;
	}
	return 0;
}

void aic_sdmc_idma_disable(struct aic_sdmc *host)
{
	u32 temp;

	temp = sdmc_readl(host, SDMC_HCTRL1);
	temp &= ~SDMC_HCTRL1_USE_IDMAC;
	temp |= SDMC_HCTRL1_DMA_RESET;
	sdmc_writel(host, SDMC_HCTRL1, temp);

	temp = sdmc_readl(host, SDMC_PBUSCFG);
	temp &= ~(SDMC_PBUSCFG_IDMAC_EN | SDMC_PBUSCFG_IDMAC_FB);
	temp |= SDMC_PBUSCFG_IDMAC_SWR;
	sdmc_writel(host, SDMC_PBUSCFG, temp);
}

static void aic_sdmc_idma_prepare_desc(struct aic_sdmc_idma_desc *idmac,
				       u32 flags, u32 cnt, u32 addr)
{
	struct aic_sdmc_idma_desc *desc = idmac;

	desc->flags = flags;
	desc->cnt = cnt;
	desc->addr = addr;
	if (flags & SDMC_IDMAC_LD)
		desc->next_addr = 0;  /* terminate chain */
	else
		desc->next_addr = (ulong)desc + sizeof(struct aic_sdmc_idma_desc);
}

static void aic_sdmc_idma_prepare(struct aic_sdmc *host,
				  struct mmc_data *data,
				  struct aic_sdmc_idma_desc *cur_idma,
				  void *bounce_buffer)
{
	unsigned long ctrl;
	unsigned int i = 0, flags, cnt, blk_cnt;
	ulong data_start, data_end;

	blk_cnt = data->blocks;
	sdmc_writel(host, SDMC_IDMAST, 0xFFFFFFFF);

	data_start = (ulong)cur_idma;
	sdmc_writel(host, SDMC_IDMASADDR, (ulong)cur_idma);

	do {
		/* Last descriptor: LD only, no CH (DMA follows CH into
		 * garbage next_addr otherwise, Linux does the same) */
		flags = SDMC_IDMAC_OWN;
		flags |= (i == 0) ? SDMC_IDMAC_FS : 0;
		if (blk_cnt <= 8) {
			flags |= SDMC_IDMAC_LD;
			cnt = data->blocksize * blk_cnt;
		} else {
			flags |= SDMC_IDMAC_CH;
			cnt = data->blocksize * 8;
		}

		aic_sdmc_idma_prepare_desc(cur_idma, flags, cnt,
					   (ulong)bounce_buffer +
					   (i * PAGE_SIZE));

		cur_idma++;
		if (blk_cnt <= 8)
			break;
		blk_cnt -= 8;
		i++;
	} while (1);

	data_end = (ulong)cur_idma;
	flush_dcache_range(data_start, roundup(data_end, ARCH_DMA_MINALIGN));

	ctrl = sdmc_readl(host, SDMC_HCTRL1);
	ctrl |= SDMC_HCTRL1_USE_IDMAC | SDMC_HCTRL1_DMA_EN;
	sdmc_writel(host, SDMC_HCTRL1, ctrl);

	ctrl = sdmc_readl(host, SDMC_PBUSCFG);
	ctrl |= SDMC_PBUSCFG_IDMAC_FB | SDMC_PBUSCFG_IDMAC_EN;
	sdmc_writel(host, SDMC_PBUSCFG, ctrl);
}

static unsigned int aic_sdmc_get_timeout(struct mmc *mmc,
					 const unsigned int size)
{
	unsigned int timeout;

	timeout = size * 8;
	timeout /= mmc->bus_width;
	if (mmc->capacity < 1000000000)
		timeout *= 50;		/* < 1GB, wait 50 times as long */
	else
		timeout *= 10;		/* wait 10 times as long */

	timeout /= (mmc->clock / MSEC_PER_SEC);
	timeout /= mmc->ddr_mode ? 2 : 1;
	timeout = (timeout < MSEC_PER_SEC) ? MSEC_PER_SEC : timeout;
	return timeout;
}

static int aic_sdmc_fifo_rdy(struct aic_sdmc *host, u32 bit, u32 *len)
{
	u32 timeout = SDMC_TIMEOUT;

	*len = sdmc_readl(host, SDMC_CTRST);
	while (--timeout && (*len & bit)) {
		udelay(200);
		*len = sdmc_readl(host, SDMC_CTRST);
	}

	if (!timeout) {
		pr_warn("%s() - FIFO underflow timeout\n", __func__);
		return -ETIMEDOUT;
	}

	return 0;
}

static int aic_sdmc_data_rx(struct aic_sdmc *host, u32 *buf, u32 size)
{
	u32 i, len = 0;

	sdmc_writel(host, SDMC_OINTST, SDMC_INT_RXDR | SDMC_INT_DAT_DONE);
	while (size) {
		if (aic_sdmc_fifo_rdy(host, SDMC_CTRST_FIFO_EMPTY, &len) < 0)
			return size;

		len = SDMC_CTRST_FCNT(len);
		len = min(size, len);
		for (i = 0; i < len; i++)
			*buf++ = sdmc_readl(host, SDMC_FIFO_DATA);
		size = size > len ? (size - len) : 0;
	}

	return size;
}

static int aic_sdmc_data_tx(struct aic_sdmc *host, u32 *buf, u32 size)
{
	u32 i, len = 0;
	u32 fifo_depth = (((host->fifoth_val & RX_WMARK_MASK) >>
			    RX_WMARK_SHIFT) + 1) * 2;

	while (size) {
		if (aic_sdmc_fifo_rdy(host, SDMC_CTRST_FIFO_FULL, &len) < 0)
			return size;

		len = fifo_depth - SDMC_CTRST_FCNT(len);
		len = min(size, len);
		for (i = 0; i < len; i++)
			sdmc_writel(host, SDMC_FIFO_DATA, *buf++);
		size = size > len ? (size - len) : 0;
	}

	sdmc_writel(host, SDMC_OINTST, SDMC_INT_TXDR);
	return size;
}

static int aic_sdmc_data_transfer(struct aic_sdmc *host, struct mmc_data *data)
{
	struct mmc *mmc = host->mmc;
	int ret = 0;
	u32 timeout, mask, size, total;
	ulong start = get_timer(0);

	total = data->blocksize * data->blocks;
	timeout = aic_sdmc_get_timeout(mmc, total);

	size = total / 4;
	for (;;) {
		mask = sdmc_readl(host, SDMC_OINTST);
		if (mask & (SDMC_DATA_ERR | SDMC_DATA_TOUT)) {
			pr_err("%s() Data error! size %d/%d, mode %s-%s, status 0x%x\n",
			       __func__, size * 4, total,
				host->fifo_mode ? "FIFO" : "IDMA",
				data->flags == MMC_DATA_READ ? "Read" : "Write", mask);
			ret = -EINVAL;
			break;
		}

		if (host->fifo_mode && size) {
			if (data->flags == MMC_DATA_READ &&
			    (mask & (SDMC_INT_RXDR | SDMC_INT_DAT_DONE)))
				size = aic_sdmc_data_rx(host, (u32 *)data->dest, size);
			else if (data->flags == MMC_DATA_WRITE &&
				 (mask & SDMC_INT_TXDR))
				size = aic_sdmc_data_tx(host, (u32 *)data->src, size);
		}

		if (mask & SDMC_INT_DAT_DONE) {
			ret = 0;
			break;
		}

		if (get_timer(start) > timeout) {
			pr_warn("%s() Data timeout %d! size %d/%d, mode %s-%s, status 0x%x\n",
				__func__, timeout, size * 4, total,
				host->fifo_mode ? "FIFO" : "IDMA",
				data->flags == MMC_DATA_READ ? "Read" : "Write", mask);
			ret = -ETIMEDOUT;
			break;
		}
	}

	sdmc_writel(host, SDMC_OINTST, mask);

	return ret;
}

static int aic_sdmc_set_transfer_mode(struct aic_sdmc *host,
				      struct mmc_data *data)
{
	unsigned long mode = SDMC_CMD_DAT_EXP;

	if (data->flags & MMC_DATA_WRITE)
		mode |= SDMC_CMD_DAT_WR;

	return mode;
}

static int aic_sdmc_reset(struct aic_sdmc *host, u32 value)
{
	unsigned long timeout = SDMC_TIMEOUT;
	u32 ctrl;

	ctrl = sdmc_readl(host, SDMC_HCTRL1);
	ctrl |= value;
	sdmc_writel(host, SDMC_HCTRL1, ctrl);

	while (timeout--) {
		ctrl = sdmc_readl(host, SDMC_HCTRL1);
		if (!(ctrl & value))
			return 0;
		udelay(100);
	}
	return -ETIME;
}

#ifdef CONFIG_DM_MMC
static int aic_sdmc_send_cmd(struct udevice *dev, struct mmc_cmd *cmd,
			     struct mmc_data *data)
{
	struct mmc *mmc = mmc_get_mmc_dev(dev);
#else
static int aic_sdmc_send_cmd(struct mmc *mmc, struct mmc_cmd *cmd,
			     struct mmc_data *data)
{
#endif
	struct aic_sdmc *host = mmc->priv;

	ALLOC_CACHE_ALIGN_BUFFER(struct aic_sdmc_idma_desc, cur_idma,
				 data ? DIV_ROUND_UP(data->blocks, 8) : 0);
	int ret = 0, flags = 0;
	unsigned int timeout = 500;
	u32 mask;
	ulong start = get_timer(0);
	struct bounce_buffer bbstate;

	if (cmd->cmdidx != MMC_CMD_STOP_TRANSMISSION) {
		while (sdmc_readl(host, SDMC_CTRST) & SDMC_CTRST_BUSY) {
			if (get_timer(start) > timeout) {
				pr_warn("%s() - Data transfer is busy\n",
					__func__);
				return -ETIMEDOUT;
			}
		}
	}

	sdmc_writel(host, SDMC_OINTST, SDMC_INT_ALL);
	if (data) {
		if ((data->blocksize * data->blocks) < 512)
			host->fifo_mode = true;
		else
			host->fifo_mode = false;

		sdmc_writel(host, SDMC_BLKSIZ, data->blocksize);
		sdmc_writel(host, SDMC_BLKCNT, data->blocks);
		aic_sdmc_reset(host, SDMC_HCTRL1_FIFO_RESET);

		if (!host->fifo_mode) {
			ret = aic_sdmc_idma_start(host, data, &bbstate);
			if (ret)
				return ret;

			aic_sdmc_idma_prepare(host, data, cur_idma,
					      bbstate.bounce_buffer);
		} else {
			if (sdmc_readl(host, SDMC_PBUSCFG) & SDMC_PBUSCFG_IDMAC_EN)
				aic_sdmc_idma_disable(host);
		}
	}

	sdmc_writel(host, SDMC_CMDARG, cmd->cmdarg);

	if (data)
		flags = aic_sdmc_set_transfer_mode(host, data);

	if ((cmd->resp_type & MMC_RSP_136) && (cmd->resp_type & MMC_RSP_BUSY))
		return -1;

	if (cmd->cmdidx == MMC_CMD_GO_IDLE_STATE)
		flags |= SDMC_CMD_INIT;

	if (cmd->cmdidx == MMC_CMD_STOP_TRANSMISSION)
		flags |= SDMC_CMD_STOP;
	else
		flags |= SDMC_CMD_PRV_DAT_WAIT;

	if (cmd->resp_type & MMC_RSP_PRESENT) {
		flags |= SDMC_CMD_RESP_EXP;
		if (cmd->resp_type & MMC_RSP_136)
			flags |= SDMC_CMD_RESP_LEN;
	}

	if (cmd->resp_type & MMC_RSP_CRC)
		flags |= SDMC_CMD_RESP_CRC;

	flags |= (cmd->cmdidx | SDMC_CMD_START | SDMC_CMD_USE_HOLD_REG);

	sdmc_writel(host, SDMC_CMD, flags);

	start = get_timer(0);
	timeout = 300;
	for (;;) {
		mask = sdmc_readl(host, SDMC_OINTST);
		if (mask & SDMC_INT_CMD_DONE) {
			if (!data)
				sdmc_writel(host, SDMC_OINTST, mask);
			break;
		}
		if (get_timer(start) > timeout) {
		pr_warn("%s()%d - Wait CMD%d done timeout.\n", __func__,
			__LINE__, cmd->cmdidx);
		return -ETIMEDOUT;
		}
	}
	if (mask & SDMC_INT_RTO) {
		pr_debug("%s()%d - CMD%d Response Timeout.\n",
			 __func__, __LINE__, cmd->cmdidx);
		return -ETIMEDOUT;
	} else if (mask & SDMC_INT_RESP_ERR) {
		pr_err("%s()%d - CMD%d Response Error.\n",
		       __func__, __LINE__, cmd->cmdidx);
		return -EIO;
	} else if ((cmd->resp_type & MMC_RSP_CRC) &&
		   (mask & SDMC_INT_RCRC)) {
		pr_err("%s()%d - CMD%d Response CRC Error.\n",
		       __func__, __LINE__, cmd->cmdidx);
		return -EIO;
	}

	if (cmd->resp_type & MMC_RSP_PRESENT) {
		if (cmd->resp_type & MMC_RSP_136) {
			cmd->response[0] = sdmc_readl(host, SDMC_RESP3);
			cmd->response[1] = sdmc_readl(host, SDMC_RESP2);
			cmd->response[2] = sdmc_readl(host, SDMC_RESP1);
			cmd->response[3] = sdmc_readl(host, SDMC_RESP0);
		} else {
			cmd->response[0] = sdmc_readl(host, SDMC_RESP0);
		}
	}

	/*
	 * R1b commands (e.g. CMD6 SWITCH) keep DAT0 low while the card is
	 * busy. The caller may change the clock right after (HS200->HS
	 * downgrade in mmc_deinit), which glitches the card mid-switch and
	 * leaves it stuck in HS200. Wait for DAT0 to go high before
	 * returning.
	 */
	if (cmd->resp_type & MMC_RSP_BUSY) {
		int busy_tmo = 100000;	/* 100000 * 10us = 1s */

		while (busy_tmo--) {
			u32 val = sdmc_readl(host, SDMC_CTRST);

			/* Register value is inverted of DAT0 */
			if (!((val & DAT0_STATUS_MSK) >> DAT0_STATUS_OFS))
				break;
			udelay(10);
		}
		if (busy_tmo < 0)
			pr_warn("%s()%d - CMD%d busy timeout.\n", __func__,
				__LINE__, cmd->cmdidx);
	}

	if (data) {
		ret = aic_sdmc_data_transfer(host, data);

		if (!host->fifo_mode)
			ret = aic_sdmc_idma_stop(host, &bbstate, data->flags);
	}

	return ret;
}

static void aic_sdmc_set_ext_clk_mux(struct aic_sdmc *host, u32 mux)
{
	u32 temp = sdmc_readl(host, SDMC_DLYCTRL);

	temp &= ~SDMC_DLYCTRL_EXT_CLK_MUX_MASK;
	switch (mux) {
	case 1:
		temp |= (u32)SDMC_DLYCTRL_EXT_CLK_MUX_1 <<
			SDMC_DLYCTRL_EXT_CLK_MUX_SHIFT;
		break;
	case 2:
		temp |= SDMC_DLYCTRL_EXT_CLK_MUX_2 <<
			SDMC_DLYCTRL_EXT_CLK_MUX_SHIFT;
		break;
	case 4:
	default:
		temp |= SDMC_DLYCTRL_EXT_CLK_MUX_4 <<
			SDMC_DLYCTRL_EXT_CLK_MUX_SHIFT;
		break;
	}

	sdmc_writel(host, SDMC_DLYCTRL, temp);
}

static u32 aic_sdmc_get_best_div(u32 sclk, u32 target_freq)
{
	u32 down, up, f_down, f_up;

	down = sclk / target_freq;
	up = DIV_ROUND_UP(sclk, target_freq);

	f_down = down == 0 ? sclk : sclk / down;
	f_up = up == 0 ? sclk : sclk / up;

	/* Select the closest div parameter */
	if ((f_down - target_freq) < (target_freq - f_up))
		return down;
	return up;
}

static int aic_sdmc_setup_bus(struct aic_sdmc *host, u32 freq)
{
	u32 mux, div, status;
	int timeout = SDMC_TIMEOUT;
	unsigned long sclk;
	u32 temp;

	if ((freq == host->clock) || (freq == 0))
		return 0;

	if (host->get_mmc_clk)
		sclk = host->get_mmc_clk(host, freq);
	else if (host->bus_hz)
		sclk = host->bus_hz;
	else {
		pr_err("%s: Didn't get source clock value.\n", __func__);
		return -EINVAL;
	}

	if (sclk == freq) {
		/* bypass mode */
		mux = 1;
		div = 0;
	} else {
		div = aic_sdmc_get_best_div(sclk, freq);
		if (div <= 4) {
			mux = DIV_ROUND_UP(div, 2);
		} else {
			if (div % 8)
				mux = 2;
			else
				mux = 4;
		}
		div /= mux * 2;
		if (div > SDMC_CLKCTRL_DIV_MAX)
			div = SDMC_CLKCTRL_DIV_MAX;
	}
	aic_sdmc_set_ext_clk_mux(host, mux);

	/*
	 * The sample point tuned for HS200 (mux 1 bypass path) is invalid
	 * on the slow mux paths. When switching away from mux 1, restore
	 * the DTS-calibrated sample point so card responses can still be
	 * read, e.g. by mmc_deinit() during bootm device cleanup.
	 */
	if (mux != 1) {
		u32 smpl;

		smpl = sdmc_readl(host, SDMC_DLYCTRL);
		smpl &= ~(SDMC_DLYCTRL_CLK_SMP_PHA_MASK |
			  SDMC_DLYCTRL_CLK_SMP_DLY_MASK);
		smpl |= host->sample_phase << SDMC_DLYCTRL_CLK_SMP_PHA_SHIFT;
		smpl |= host->sample_delay << SDMC_DLYCTRL_CLK_SMP_DLY_SHIFT;
		sdmc_writel(host, SDMC_DLYCTRL, smpl);
	}

	pr_info("SDMC%d Buswidth %d, sclk %ld KHz, req %d KHz, actual %ld KHz, div %d-%d\n",
		host->dev_index, host->mmc->bus_width, sclk / 1000,
		freq / 1000,
		div ? sclk / mux / div / 2 / 1000 : sclk / mux / 1000,
		mux, div);

	temp = sdmc_readl(host, SDMC_CLKCTRL);
	temp &= ~SDMC_CLKCTRL_EN;
	sdmc_writel(host, SDMC_CLKCTRL, temp);

	temp = sdmc_readl(host, SDMC_CLKCTRL);
	temp &= ~SDMC_CLKCTRL_DIV_MASK;
	temp |= (div << SDMC_CLKCTRL_DIV_SHIFT) & SDMC_CLKCTRL_DIV_MASK;
	sdmc_writel(host, SDMC_CLKCTRL, temp);

	sdmc_writel(host, SDMC_CMD, SDMC_CMD_PRV_DAT_WAIT |
			SDMC_CMD_UPD_CLK | SDMC_CMD_START);

	do {
		status = sdmc_readl(host, SDMC_CMD);
		if (timeout-- < 0) {
			pr_warn("%s: Timeout!\n", __func__);
			return -ETIMEDOUT;
		}
	} while (status & SDMC_CMD_START);

	temp = sdmc_readl(host, SDMC_CLKCTRL);
	temp |= SDMC_CLKCTRL_EN | SDMC_CLKCTRL_LOW_PWR;
	sdmc_writel(host, SDMC_CLKCTRL, temp);

	sdmc_writel(host, SDMC_CMD, SDMC_CMD_PRV_DAT_WAIT |
			SDMC_CMD_UPD_CLK | SDMC_CMD_START);

	timeout = SDMC_TIMEOUT;
	do {
		status = sdmc_readl(host, SDMC_CMD);
		if (timeout-- < 0) {
			pr_warn("%s: Timeout!\n", __func__);
			return -ETIMEDOUT;
		}
	} while (status & SDMC_CMD_START);

	host->clock = freq;

	return 0;
}

static int aic_sdmc_init(struct mmc *mmc)
{
	u32 temp;
	struct aic_sdmc *host = mmc->priv;

	if (host->board_init)
		host->board_init(host);

	if (aic_sdmc_reset(host, SDMC_HCTRL1_RESET_ALL)) {
		pr_err("%s() - Failed to reset!\n", __func__);
		return -EIO;
	}

	aic_sdmc_setup_bus(host, mmc->cfg->f_min);

	sdmc_writel(host, SDMC_OINTST, 0xFFFFFFFF);
	sdmc_writel(host, SDMC_INTEN, 0);

	sdmc_writel(host, SDMC_TTMC, 0xFFFFFFFF);

	sdmc_writel(host, SDMC_IDMAINTEN, 0);
	sdmc_writel(host, SDMC_PBUSCFG, 1);

	if (!host->fifoth_val) {
		u32 fifo_size;

		fifo_size = sdmc_readl(host, SDMC_FIFOCFG);
		fifo_size = ((fifo_size & RX_WMARK_MASK) >> RX_WMARK_SHIFT) + 1;
		host->fifoth_val = MSIZE(0x2) | RX_WMARK(fifo_size / 2 - 1) |
				TX_WMARK(fifo_size / 2);
	}
	sdmc_writel(host, SDMC_FIFOCFG, host->fifoth_val);

	temp = sdmc_readl(host, SDMC_DLYCTRL);
	temp &= ~SDMC_DLYCTRL_CLK_DRV_PHA_MASK;
	temp &= ~SDMC_DLYCTRL_CLK_SMP_PHA_MASK;
	temp |= host->driver_phase << SDMC_DLYCTRL_CLK_DRV_PHA_SHIFT |
		host->driver_delay << SDMC_DLYCTRL_CLK_DRV_DLY_SHIFT |
		host->sample_phase << SDMC_DLYCTRL_CLK_SMP_PHA_SHIFT |
		host->sample_delay << SDMC_DLYCTRL_CLK_SMP_DLY_SHIFT;
	sdmc_writel(host, SDMC_DLYCTRL, temp);

	temp = sdmc_readl(host, SDMC_CLKCTRL);
	temp &= ~SDMC_CLKCTRL_EN;
	sdmc_writel(host, SDMC_CLKCTRL, temp);
	return 0;
}

#ifdef CONFIG_DM_MMC
static int aic_sdmc_set_ios(struct udevice *dev)
{
	struct mmc *mmc = mmc_get_mmc_dev(dev);
#else
static int aic_sdmc_set_ios(struct mmc *mmc)
{
#endif
	u32 temp;
	struct aic_sdmc *host = (struct aic_sdmc *)mmc->priv;
	u32 ctype, regs;

	aic_sdmc_setup_bus(host, mmc->clock);
	switch (mmc->bus_width) {
	case 8:
		ctype = SDMC_HCTRL2_BW_8BIT;
		break;
	case 4:
		ctype = SDMC_HCTRL2_BW_4BIT;
		break;
	default:
		ctype = SDMC_HCTRL2_BW_1BIT;
		break;
	}

	temp = sdmc_readl(host, SDMC_HCTRL2);
	temp &= ~(0x3 << 28);
	temp |= ctype;
	sdmc_writel(host, SDMC_HCTRL2, temp);

	regs = sdmc_readl(host, SDMC_HCTRL2);
	if (mmc->ddr_mode)
		regs |= SDMC_DDR_MODE;
	else
		regs &= ~SDMC_DDR_MODE;

	/* Signal voltage, same as Linux artinchip_mmc_switch_voltage() */
	if (mmc->signal_voltage == MMC_SIGNAL_VOLTAGE_180)
		regs |= SDMC_HCTRL2_VOLT_18V;
	else
		regs &= ~SDMC_HCTRL2_VOLT_18V;

	sdmc_writel(host, SDMC_HCTRL2, regs);

	if (host->clksel)
		host->clksel(host);

#if CONFIG_IS_ENABLED(DM_REGULATOR)
	if (mmc->vqmmc_supply) {
		int ret;

		if (mmc->signal_voltage == MMC_SIGNAL_VOLTAGE_180)
			regulator_set_value(mmc->vqmmc_supply, 1800000);
		else
			regulator_set_value(mmc->vqmmc_supply, 3300000);

		ret = regulator_set_enable_if_allowed(mmc->vqmmc_supply, true);
		if (ret)
			return ret;
	}
#endif

	return 0;
}

static int aic_sdmc_wait_dat0(struct udevice *dev, int state, int timeout_us)
{
	struct mmc *mmc = mmc_get_mmc_dev(dev);
	struct aic_sdmc *host = mmc->priv;
	bool wait_state = !!state;
	bool dat0_state;
	u32 val;

	timeout_us = DIV_ROUND_UP(timeout_us, 10); /* check every 10 us. */
	while (timeout_us--) {
		val = sdmc_readl(host, SDMC_CTRST);
		/* Value in register is inverted of dat0 */
		dat0_state = !((val & DAT0_STATUS_MSK) >> DAT0_STATUS_OFS);
		if (dat0_state == wait_state)
			return 0;
		udelay(10);
	}
	return -ETIMEDOUT;
}

#ifdef MMC_SUPPORTS_TUNING
#define TUNING_RETRIES		3
#define SMP_DLY_STEPS	(SDMC_DLYCTRL_CLK_SMP_DLY_MAX + 1)	/* 32 */

/*
 * Tuning parameter slot: filled by the SPL stage-1 disk pre-read,
 * consumed by execute_tuning() in stage 2 (same image). Structure and
 * accessor inlines live in <artinchip/mmc-tune.h>. Zero-initialized
 * (magic == 0) means no parameter: execute_tuning() runs the full scan.
 */
struct aic_sdmc_tune_param g_aic_sdmc_tune_param;

/*
 * HS200/HS400 tuning. Two-dimensional scan over
 * (sample phase 0~3) x (sample delay 0~31):
 *
 * 1. For every (phase, delay) point, send one CMD21 tuning block and
 *    record pass/fail. A point that fails once gets one retry probe to
 *    filter out false negatives.
 * 2. Per phase, find the longest consecutive run of passing delays and
 *    its middle.
 * 3. Pick the phase with the widest run as the final candidate.
 * 4. Verify the candidate with TUNING_RETRIES CMD21s plus a real
 *    4-block read (the same path as GPT reads).
 *
 * Scanning the delay chain is required because at HS200 (198 MHz) the
 * 4 coarse phases alone (90-degree steps) may leave the sample point
 * on the edge of the data eye (seen on Foresee eMMC: phase 1 passes
 * short tuning blocks but fails real 512-byte data with DCRC).
 */
static void aic_sdmc_set_smpl(struct aic_sdmc *host, u8 phase, u8 dly)
{
	u32 clksel = sdmc_readl(host, SDMC_DLYCTRL);

	clksel &= ~(SDMC_DLYCTRL_CLK_SMP_PHA_MASK |
		    SDMC_DLYCTRL_CLK_SMP_DLY_MASK);
	clksel |= phase << SDMC_DLYCTRL_CLK_SMP_PHA_SHIFT;
	clksel |= dly << SDMC_DLYCTRL_CLK_SMP_DLY_SHIFT;
	sdmc_writel(host, SDMC_DLYCTRL, clksel);
}

/* one CMD21 probe at the current DLYCTRL setting, with one retry */
static int aic_sdmc_tuning_probe(struct mmc *mmc, u32 opcode)
{
	if (!mmc_send_tuning(mmc, opcode, NULL))
		return 0;
	/* second chance to avoid false negative */
	return mmc_send_tuning(mmc, opcode, NULL);
}

/*
 * A failed probe at a bad (phase, delay) point may leave the SDMC
 * CONTROLLER stuck mid-protocol (its CMD response sampling shares the
 * same DLYCTRL): a mis-sampled response makes send_cmd return early
 * while the controller state machine is still busy, so even a
 * known-good sample point can no longer get a response.
 *
 * Recover with a controller reset (HCTRL1_RESET_ALL - does not touch
 * the card, and DLYCTRL mux bits survive it, same as aic_sdmc_init),
 * then CMD13 SEND_STATUS at the known-good point (delay 0).
 * Returns 0 if the card is alive, -EIO if it is dead.
 */
static int aic_sdmc_tuning_resync(struct aic_sdmc *host, struct mmc *mmc,
				  u8 phase)
{
	struct mmc_cmd cmd;
	int i;

	if (aic_sdmc_reset(host, SDMC_HCTRL1_RESET_ALL)) {
		pr_warn("SDMC%d tuning: controller reset failed\n",
			host->dev_index);
		return -EIO;
	}
	sdmc_writel(host, SDMC_OINTST, 0xFFFFFFFF);
	sdmc_writel(host, SDMC_INTEN, 0);
	sdmc_writel(host, SDMC_TTMC, 0xFFFFFFFF);
	sdmc_writel(host, SDMC_IDMAINTEN, 0);
	sdmc_writel(host, SDMC_PBUSCFG, 1);
	sdmc_writel(host, SDMC_FIFOCFG, host->fifoth_val);

	/* The reset kills the clock config, re-apply it */
	{
		uint clock = host->clock;

		host->clock = 0;	/* force setup_bus to run */
		if (aic_sdmc_setup_bus(host, clock))
			return -EIO;
	}

	aic_sdmc_set_smpl(host, phase, 0);
	cmd.cmdidx = MMC_CMD_SEND_STATUS;
	cmd.cmdarg = mmc->rca << 16;
	cmd.resp_type = MMC_RSP_R1;

	for (i = 0; i < 2; i++) {
		mdelay(1);
		if (!mmc_send_cmd(mmc, &cmd, NULL))
			return 0;
	}

	return -EIO;
}

/*
 * Read 4 real 512-byte blocks (same path as GPT entry reads) to verify
 * the selected sample point. CMD21's 128-byte block is too short to
 * expose DCRC on marginal points.
 */
static int aic_sdmc_tuning_read_check(struct mmc *mmc)
{
	struct mmc_cmd cmd;
	struct mmc_data data;
	ALLOC_CACHE_ALIGN_BUFFER(u8, buf, 4 * 512);
	int err;

	cmd.cmdidx = MMC_CMD_READ_MULTIPLE_BLOCK;
	cmd.cmdarg = 0;		/* LBA 0, MBR/GPT header area */
	cmd.resp_type = MMC_RSP_R1;
	data.dest = (void *)buf;
	data.blocks = 4;
	data.blocksize = 512;
	data.flags = MMC_DATA_READ;

	err = mmc_send_cmd(mmc, &cmd, &data);
	if (!err) {
		cmd.cmdidx = MMC_CMD_STOP_TRANSMISSION;
		cmd.cmdarg = 0;
		cmd.resp_type = MMC_RSP_R1b;
		err = mmc_send_cmd(mmc, &cmd, NULL);
	}

	return err;
}

/*
 * Apply (phase, delay) and verify with the same criteria as the full
 * scan: TUNING_RETRIES CMD21 blocks plus a real 4-block read. On
 * failure the DTS-calibrated sample point is restored so the caller
 * never leaves a bad point behind.
 */
static int aic_sdmc_tuning_verify_point(struct mmc *mmc, u32 opcode,
					u8 phase, u8 dly)
{
	struct aic_sdmc *host = mmc->priv;
	int tries, pass_cnt;

	aic_sdmc_set_smpl(host, phase, dly);
	pass_cnt = 0;
	for (tries = 0; tries < TUNING_RETRIES; tries++) {
		sdmc_writel(host, SDMC_TTMC, 0xfffffff);
		if (mmc_send_tuning(mmc, opcode, NULL))
			break;
		pass_cnt++;
	}
	if (pass_cnt != TUNING_RETRIES) {
		pr_err("SDMC%d tuning verify CMD21 failed (%d/%d)\n",
		       host->dev_index, pass_cnt, TUNING_RETRIES);
		aic_sdmc_set_smpl(host, host->sample_phase, host->sample_delay);
		return -EIO;
	}

	if (aic_sdmc_tuning_read_check(mmc)) {
		pr_err("SDMC%d tuning verify real read failed\n",
		       host->dev_index);
		aic_sdmc_set_smpl(host, host->sample_phase, host->sample_delay);
		return -EIO;
	}

	return 0;
}

/* Full 2D scan over (phase 0~3) x (delay 0~31); on success the best
 * point is applied and verified, and returned through @best_phase/
 * @best_dly so the caller can persist it. */
static int aic_sdmc_tuning_full_scan(struct mmc *mmc, u32 opcode,
				     u8 *best_phase, u8 *best_dly)
{
	struct aic_sdmc *host = mmc->priv;
	u8 pass_map[4][SMP_DLY_STEPS];
	u8 phase, dly, bphase = 0, bdly = 0;
	int run, best_run, run_start, best_start;
	int best_len = 0, ret;

	memset(pass_map, 0, sizeof(pass_map));

	/* Phase 1: scan all (phase, delay) points with CMD21 */
	for (phase = 0; phase < 4; phase++) {
		for (dly = 0; dly < SMP_DLY_STEPS; dly++) {
			aic_sdmc_set_smpl(host, phase, dly);
			sdmc_writel(host, SDMC_TTMC, 0xfffffff);
			if (!aic_sdmc_tuning_probe(mmc, opcode)) {
				pass_map[phase][dly] = 1;
			} else {
				/*
				 * A bad sample point may desync the card
				 * (CMD response sampling shares DLYCTRL).
				 * Re-sync at delay 0 before continuing.
				 */
				if (aic_sdmc_tuning_resync(host, mmc, phase)) {
					pr_warn("SDMC%d tuning: card dead at phase %d delay %d, abort scan\n",
						host->dev_index, phase, dly);
					phase = 4;	/* exit outer loop */
					break;
				}
			}
		}
	}

	/* Phase 2: longest consecutive pass window per phase */
	best_len = 0;
	for (phase = 0; phase < 4; phase++) {
		run = 0;
		run_start = -1;
		best_run = 0;
		best_start = -1;

		for (dly = 0; dly < SMP_DLY_STEPS; dly++) {
			if (pass_map[phase][dly]) {
				if (run_start < 0)
					run_start = dly;
				run++;
				if (run > best_run) {
					best_run = run;
					best_start = run_start;
				}
			} else {
				run = 0;
				run_start = -1;
			}
		}

		pr_debug("SDMC%d tuning phase %d: window %d @ delay %d\n",
			 host->dev_index, phase, best_run, best_start);

		if (best_run > best_len) {
			best_len = best_run;
			bphase = phase;
			bdly = best_start + (best_run - 1) / 2;
		}
	}

	pr_info("SDMC%d tuning best: phase %d delay %d (window %d)\n",
		host->dev_index, bphase, bdly, best_len);
	if (!best_len) {
		/* Restore the DTS default before downgrade */
		aic_sdmc_set_smpl(host, host->sample_phase, host->sample_delay);
		return -EIO;
	}

	/* Phase 3: apply and verify */
	ret = aic_sdmc_tuning_verify_point(mmc, opcode, bphase, bdly);
	if (ret)
		return ret;

	pr_info("SDMC%d tuning done, DLYCTRL=0x%x\n",
		host->dev_index, sdmc_readl(host, SDMC_DLYCTRL));

	*best_phase = bphase;
	*best_dly = bdly;
	return 0;
}

static int aic_sdmc_execute_tuning(struct udevice *dev, uint opcode)
{
	struct mmc *mmc = mmc_get_mmc_dev(dev);
	struct aic_sdmc *host = mmc->priv;
	u8 phase = 0, dly = 0;
	int ret;

	pr_info("SDMC%d tuning start, DLYCTRL=0x%x\n",
		host->dev_index, sdmc_readl(host, SDMC_DLYCTRL));

	/*
	 * Fast path: consume a parameter put into the in-image param slot
	 * (g_aic_sdmc_tune_param) by the SPL stage-1 pre-read from disk
	 * (falcon path) or by an earlier full scan in this boot.
	 * Verification uses the same criteria as the full scan, so a stale
	 * parameter never goes unnoticed: on miss we fall back to the full
	 * scan instead of failing.
	 */
	if (!aic_sdmc_tune_param_load(&phase, &dly)) {
		pr_info("SDMC%d tuning fast-path: phase %d delay %d\n",
			host->dev_index, phase, dly);
		if (!aic_sdmc_tuning_verify_point(mmc, opcode, phase, dly)) {
			pr_info("SDMC%d tuning fast-path hit, DLYCTRL=0x%x\n",
				host->dev_index,
				sdmc_readl(host, SDMC_DLYCTRL));
			return 0;
		}
		pr_info("SDMC%d tuning fast-path miss, fallback to full scan\n",
			host->dev_index);
	}

	/* Slow path: full scan; write the result back to the param slot so
	 * the SPL stage-2 persist step can store it on disk (and so a later
	 * mmc re-init in the same boot can reuse it). */
	ret = aic_sdmc_tuning_full_scan(mmc, opcode, &phase, &dly);
	if (!ret) {
		aic_sdmc_tune_param_save(phase, dly);
		pr_info("SDMC%d tuning saved: phase %d delay %d\n",
			host->dev_index, phase, dly);
	}
	return ret;
}
#endif

#ifdef CONFIG_DM_MMC
const struct dm_mmc_ops aic_dmmmc_ops = {
	.send_cmd	= aic_sdmc_send_cmd,
	.set_ios	= aic_sdmc_set_ios,
#ifdef MMC_SUPPORTS_TUNING
	.execute_tuning	= aic_sdmc_execute_tuning,
#endif
	.wait_dat0	= aic_sdmc_wait_dat0,
};
#else
static const struct mmc_ops aic_mmc_ops = {
	.send_cmd	= aic_sdmc_send_cmd,
	.set_ios	= aic_sdmc_set_ios,
	.wait_dat0	= aic_sdmc_wait_dat0,
	.init		= aic_sdmc_init,
};
#endif

static uint aic_sdmc_get_mmc_clk(struct aic_sdmc *host, uint freq)
{
	struct udevice *dev = host->priv;
	struct aic_sdmc_priv *priv = dev_get_priv(dev);

	freq = clk_get_rate(&priv->clk);
	freq = freq / 2;
	return freq;
}

static int aic_sdmc_ofdata_to_platdata(struct udevice *dev)
{
#if !CONFIG_IS_ENABLED(OF_PLATDATA)
	struct aic_sdmc_priv *priv = dev_get_priv(dev);
	struct aic_sdmc_plat *plat = dev_get_plat(dev);
	struct aic_sdmc *host = &priv->host;
	int ret;

	host->name = dev->name;
	host->ioaddr = dev_read_addr_ptr(dev);

	ret = mmc_of_parse(dev, &plat->cfg);
	if (ret)
		return ret;

	host->buswidth = dev_read_u32_default(dev, "bus-width", 4);
	host->get_mmc_clk = aic_sdmc_get_mmc_clk;
	host->priv = dev;
	host->dev_index = dev->seq_;

	priv->fifo_depth = dev_read_u32_default(dev, "fifo-depth", 0);

	if (priv->fifo_depth < 0)
		return -EINVAL;
	priv->fifo_mode = dev_read_bool(dev, "fifo-mode");

	priv->f_max = plat->cfg.f_max;
	priv->f_min = CLOCK_MIN;
	if (!ret && priv->f_max < CLOCK_MIN)
		return -EINVAL;

	host->sample_phase = dev_read_u32_default(dev, "aic,sample-phase", 0);
	host->sample_delay = dev_read_u32_default(dev, "aic,sample-delay", 0);
	host->driver_phase = dev_read_u32_default(dev, "aic,driver-phase", 0);
	host->driver_delay = dev_read_u32_default(dev, "aic,driver-delay", 0);
#endif
	return 0;
}

static void aic_sdmc_get_platdata(struct udevice *dev)
{
#if CONFIG_IS_ENABLED(OF_PLATDATA)
	struct aic_sdmc_plat *plat = dev_get_platdata(dev);
	struct dtd_artinchip_aic_sdmc *dtplat = &plat->dtplat;
	struct aic_sdmc_priv *priv = dev_get_priv(dev);
	struct aic_sdmc *host = &priv->host;

	host->name = dev->name;
	host->ioaddr = map_sysmem(dtplat->reg[0], dtplat->reg[1]);
	host->buswidth = dtplat->bus_width;
	host->get_mmc_clk = aic_sdmc_get_mmc_clk;
	host->priv = dev;
	host->dev_index = 0;

	priv->fifo_depth = dtplat->fifo_depth;
	priv->fifo_mode = false;

	if (priv->fifo_depth < 0)
		priv->fifo_depth = 8;
	priv->f_max = dtplat->max_frequency;
	priv->f_min = CLOCK_MIN;
#endif
}

static int aic_sdmc_clk_gating(struct udevice *dev)
{
	int ret = 0;

	/* U-Boot always need to gating clock;
	 * SPL should to check the CONFIG_SPL_CLK_ARTINCHIP
	 */
#if !defined(CONFIG_SPL_BUILD) || defined(CONFIG_SPL_CLK_ARTINCHIP)
	struct aic_sdmc_priv *priv = dev_get_priv(dev);

	ret = clk_get_by_index(dev, 0, &priv->clk);
	if (ret < 0)
		return ret;
	clk_disable(&priv->clk);

	ret = reset_get_by_index(dev, 0, &priv->reset);
	if (ret && ret != -ENOENT) {
		dev_err(dev, "failed to get reset\n");
		return ret;
	}
	reset_assert(&priv->reset);

	ret = clk_enable(&priv->clk);
	if (ret) {
		dev_err(dev, "failed to enable clock (ret=%d)\n", ret);
		return ret;
	}
	ret = reset_deassert(&priv->reset);
	if (ret) {
		dev_err(dev, "failed to deassert reset\n");
		return ret;
	}
	clk_set_rate(&priv->clk, priv->f_max);
#endif
	return ret;
}

void aic_sdmc_setup_cfg(struct mmc_config *cfg, struct aic_sdmc *host,
			u32 max_clk, u32 min_clk)
{
	cfg->name = host->name;
#ifndef CONFIG_DM_MMC
	cfg->ops = &aic_mmc_ops;
#endif
	cfg->f_min = min_clk;
	cfg->voltages = MMC_VDD_32_33 | MMC_VDD_33_34 | MMC_VDD_165_195;
	cfg->b_max = CONFIG_SYS_MMC_MAX_BLK_COUNT;
}

static int aic_sdmc_probe(struct udevice *dev)
{
	struct aic_sdmc_plat *plat = dev_get_plat(dev);
	struct mmc_uclass_priv *upriv = dev_get_uclass_priv(dev);
	struct aic_sdmc_priv *priv = dev_get_priv(dev);
	struct aic_sdmc *host = &priv->host;
	int ret = 0;

	aic_sdmc_get_platdata(dev);

	ret = aic_sdmc_clk_gating(dev);
	if (ret)
		return ret;

	host->fifoth_val = MSIZE(2) | RX_WMARK(7) | TX_WMARK(8);
	host->fifo_mode = priv->fifo_mode;

	aic_sdmc_setup_cfg(&plat->cfg, host, priv->f_max, priv->f_min);

	host->mmc = &plat->mmc;
	host->mmc->priv = &priv->host;
	host->mmc->dev = dev;
	upriv->mmc = host->mmc;

	ret = aic_sdmc_init(mmc_get_mmc_dev(dev));
	sdmc_writel(host, SDMC_THRCTL,
		    (512 << SDMC_CARDTHR_SHIFT) | SDMC_CARDRDTHR_EN);

	return ret;
}

static int aic_sdmc_bind(struct udevice *dev)
{
	struct aic_sdmc_plat *plat = dev_get_plat(dev);
	struct udevice *bdev;
	int ret;

	ret = mmc_bind(dev, &plat->mmc, &plat->cfg);
	if (ret)
		return ret;

	/*
	 * The mmc blk child driver is flagged DM_FLAG_OS_PREPARE, which
	 * makes bootm run mmc_deinit() (HS200 -> HS downgrade) before
	 * jumping to the kernel. On AIC SDMC the downgrade is fragile
	 * (CMD8 response CRC errors at 52 MHz after the timing switch),
	 * and Linux re-initializes the card from scratch anyway. Clear
	 * the DRIVER flag (device_remove() checks drv->flags, not the
	 * per-device flags) so bootm skips the downgrade entirely.
	 *
	 * The cast drops the const of the udevice.driver pointer; the
	 * driver instance itself lives in a writable linker section
	 * (ll_entry), so the write is safe.
	 */
	if (!device_find_first_child(dev, &bdev))
		((struct driver *)bdev->driver)->flags &= ~DM_FLAG_OS_PREPARE;

	return 0;
}

static const struct udevice_id aic_sdmc_ids[] = {
	{ .compatible = "artinchip,aic-sdmc" },
	{ }
};

U_BOOT_DRIVER(aic_sdmc_drv) = {
	.name                     = "aic_sdmc",
	.id                       = UCLASS_MMC,
	.of_match                 = aic_sdmc_ids,
	.of_to_plat               = aic_sdmc_ofdata_to_platdata,
	.ops                      = &aic_dmmmc_ops,
	.bind                     = aic_sdmc_bind,
	.probe                    = aic_sdmc_probe,
	.priv_auto                = sizeof(struct aic_sdmc_priv),
	.plat_auto                = sizeof(struct aic_sdmc_plat),
};
