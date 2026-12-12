/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * CAN bus driver for Bosch M_CAN controller in ArtInChip SoC
 *
 * Copyright (C) 2025-2026 ArtInChip Technology Co., Ltd.
 * Authors:  Deqiang Lin <deqiang.lin@artinchip.com>
 */

#ifndef _AIC_MCAN_H_
#define _AIC_MCAN_H_

#include <linux/can/dev.h>
#include <linux/clk.h>
#include <linux/device.h>
#include <linux/netdevice.h>
#include <linux/scatterlist.h>

/* Message RAM Configuration (in bytes) */
#define SIDF_ELEMENT_SIZE	4
#define XIDF_ELEMENT_SIZE	8
#define RXF0_ELEMENT_SIZE	72
#define RXF1_ELEMENT_SIZE	72
#define RXB_ELEMENT_SIZE	72
#define TXE_ELEMENT_SIZE	8
#define TXB_ELEMENT_SIZE	72
#define TXE_DMA_BLOCK_SIZE	12

/* m_can lec values */
enum m_can_lec_type {
	LEC_NO_ERROR = 0,
	LEC_STUFF_ERROR,
	LEC_FORM_ERROR,
	LEC_ACK_ERROR,
	LEC_BIT1_ERROR,
	LEC_BIT0_ERROR,
	LEC_CRC_ERROR,
	LEC_NO_CHANGE,
};

enum m_can_mram_cfg {
	MRAM_SIDF = 0,
	MRAM_XIDF,
	MRAM_RXF0,
	MRAM_RXF1,
	MRAM_RXB,
	MRAM_TXE,
	MRAM_TXB,
	MRAM_CFG_NUM,
};

enum mcan_filter_type_t {
	FILTER_TYPE_RANGE = 0,
	FILTER_TYPE_DUAL,
	FILTER_TYPE_MASK_CLASSIC,
	FILTER_TYPE_DISABLE,
	FILTER_TYPE_MASK_XIDAM = 3,
};

enum mcan_filter_cfg_t {
	FILTER_CFG_DISABLE = 0,		/* Disable filter */
	FILTER_CFG_STORE_RXF0,		/* Store in Rx FIFO 0 if matches */
	FILTER_CFG_STORE_RXF1,		/* Store in Rx FIFO 1 if matches */
	FITLER_CFG_REJECT,		/* Reject if matches */
	FILTER_CFG_PRI_NO_STORE,	/* Set priority if matches, but no storage */
	FILTER_CFG_PRI_RXF0,		/* Set priority, store in Rx FIFO 0 if matches */
	FILTER_CFG_PRI_RXF1,		/* Set priority, store in Rx FIFO 1 if matches */
	FILTER_CFG_STORE_RXB,		/* Store in Rx Buffer if matches */
};

/* address offset and element number for each FIFO/Buffer in the Message RAM */
struct mram_cfg {
	u16 off;
	u8  num;
};

struct aic_mcan_dev;
struct aic_mcan_ops {
	/* Device specific call backs */
	int (*clear_interrupts)(struct aic_mcan_dev *cdev);
	u32 (*read_reg)(struct aic_mcan_dev *cdev, int reg);
	int (*write_reg)(struct aic_mcan_dev *cdev, int reg, int val);
	int (*read_mram)(struct aic_mcan_dev *cdev, int addr_offset, void *val, size_t val_count);
	int (*write_mram)(struct aic_mcan_dev *cdev, int addr_offset,
			  const void *val, size_t val_count);
	int (*init)(struct aic_mcan_dev *cdev);
};

struct aic_mcan_dev {
	struct can_priv can;
	struct napi_struct napi;
	struct net_device *net;
	struct device *dev;
	struct clk *cclk;

	struct sk_buff *tx_skb;

	struct aic_mcan_ops *ops;

	int version;
	u32 irqstatus;

	int pm_clock_support;

	struct mram_cfg mcfg[MRAM_CFG_NUM];

	bool opened;
	int enable_dmu;
	bool read_mram_only;

	int enable_tsu;
	int tsu_tb_counter;	// Timebase counter selector
	int tsu_ts_cap_pos;	// timestamp capture position

	bool accept_non_match;
	u16 std_filter_cnt;
	u16 ext_filter_cnt;

	bool enable_dma;
	struct dma_chan *chan_tx;
	struct dma_chan *chan_rx;
	struct dma_chan *chan_txe;

	dma_addr_t dma_buf_tx;
	dma_addr_t dma_buf_rx_txe;

	u8 *buf_tx;
	u8 *buf_rx_txe;
	struct scatterlist *sg_rx;

	u16 watermark_rx;
	u16 watermark_txe;
};

struct aic_mcan_plat_priv {
	struct aic_mcan_dev cdev;

	void __iomem *base;
	void __iomem *mram_base;
	struct reset_control *rst;
	struct resource *reg_res;
};

static inline struct aic_mcan_plat_priv *cdev_to_priv(struct aic_mcan_dev *cdev)
{
	return container_of(cdev, struct aic_mcan_plat_priv, cdev);
}

struct aic_mcan_dev *aic_mcan_allocate_dev(struct device *dev, int sizeof_priv);
void aic_mcan_free_dev(struct net_device *net);
int aic_mcan_register(struct aic_mcan_dev *cdev);
void aic_mcan_unregister(struct aic_mcan_dev *cdev);
int aic_mcan_get_clocks(struct aic_mcan_dev *cdev);
int aic_mcan_init_ram(struct aic_mcan_dev *priv);
int aic_mcan_check_mram_cfg(struct aic_mcan_dev *cdev, u32 mram_max_size);

int aic_mcan_suspend(struct device *dev);
int aic_mcan_resume(struct device *dev);

int aic_mcan_add_ext_filter(struct aic_mcan_dev *cdev,
			    enum mcan_filter_type_t type,
			    u32 id, u32 mask);
int aic_mcan_add_std_filter(struct aic_mcan_dev *cdev,
			    enum mcan_filter_type_t type,
			    u32 id, u32 mask);
int aic_mcan_clear_filter(struct aic_mcan_dev *cdev);

static inline u32 aic_mcan_read(struct aic_mcan_dev *cdev, unsigned int reg)
{
	return cdev->ops->read_reg(cdev, reg);
}

static inline void aic_mcan_write(struct aic_mcan_dev *cdev, unsigned int reg,
				  u32 val)
{
	cdev->ops->write_reg(cdev, reg, val);
}

static inline u32
aic_mcan_read_mram(struct aic_mcan_dev *cdev,
		   int addr_offset, void *val, size_t val_count)
{
	return cdev->ops->read_mram(cdev, addr_offset, val, val_count);
}

static inline int
aic_mcan_write_mram(struct aic_mcan_dev *cdev, int addr_offset,
		    const void *val, size_t val_count)
{
	return cdev->ops->write_mram(cdev, addr_offset, val, val_count);
}
#endif	/* _AIC_MCAN_H_ */
