// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Copyright (c) 2020-2026 ArtInChip Inc.
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/dmaengine.h>
#include <linux/dmapool.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/of_dma.h>
#include <linux/of_device.h>
#include <linux/platform_device.h>
#include <linux/reset.h>
#include <linux/slab.h>
#include <linux/types.h>
#include "virt-dma.h"
#include <dt-bindings/dma/aic_dma_v30.h>

static int first_phy_chan;
module_param(first_phy_chan, uint, 0644);
MODULE_PARM_DESC(first_phy_chan, "The number of first physical channel");
static bool debug;
module_param(debug, bool, 0644);
MODULE_PARM_DESC(debug, "Show more debug log");

#define DMA_IRQ_CHAN_NUM	4
#define DMA_LINK_ID_DEF         0xa1c86688
#define DMA_LINK_END_FLAG	0xFFFFFFFC
#define DMA_FIFO_SIZE		0x200
#define DMA_DRAM		1

#define DMA_IRQ_EN_REG(x)	((x) * 0x04 + 0x00)
#define DMA_IRQ_DIS_REG(x)	((x) * 0x04 + 0x20)
#define DMA_IRQ_STA_REG(x)	((x) * 0x04 + 0x40)
#define DMA_CH_STA_REG		(0xA0)

#define DMA_BUS_CFG_REG		(0x80)
#define DMA_FIFO_SIZE_REG	(0x90)

/* DMA channel config */
#define DMA_CH_CTL1_REG		(0x00)
#define DMA_CH_CTL2_REG		(0x04)
#define DMA_CH_ENABLE		BIT(0)
#define DMA_CH_ABANDON		BIT(2)
#define DMA_CH_TASK_ADD1_REG	(0x08)
#define DMA_CH_TASK_ADD2_REG	(0x0C)
#define DMA_CH_CTL3_REG		(0x10)
#define DMA_CH_CTL4_REG		(0x14)
#define DMA_CH_MEM_SET_REG	(0x18)
#define DMA_CH_TASK_BCNT_REG	(0x1c)
#define DMA_LINK_ID_REG		(0x20)
/* task config */
#define DMA_TASK_CFG1_REG	(0x24)
#define DMA_BLOCK_LEN_REG	(0x28)
#define DMA_SRC_ADDR_REG	(0x2C)
#define DMA_DST_ADDR_REG	(0x30)
#define DMA_TASK_LEN_REG	(0x34)
#define DMA_TASK_CFG2_REG	(0x38)
#define DMA_NEXT_TASK_ADD_REG	(0x3c)
#define DMA_SRC_WB_ADDR_SET_REG	(0x40)
#define DMA_DST_WB_ADDR_SET_REG	(0x44)
#define DMA_SRC_WB_DATA_REG	(0x48)
#define DMA_DST_WB_DATA_REG	(0x4C)

#define DMA_DEBUG_REG		(0x60)

/* DMA irq type*/
#define DMA_IRQ_HALF_TASK	BIT(0)
#define DMA_IRQ_ONE_TASK	BIT(1)
#define DMA_IRQ_LINK_TASK	BIT(2)
#define DMA_IRQ_ID_ERR		BIT(3)
#define DMA_IRQ_ADDR_ERR	BIT(4)
#define DMA_IRQ_RD_AHB_ERR	BIT(5)
#define DMA_IRQ_WT_AHB_ERR	BIT(6)
#define DMA_IRQ_WT_AXI_ERR	BIT(7)
#define DMA_IRQ_CH_WIDTH	(8)

#define DMA_IRQ_SHIFT(ch)	(DMA_IRQ_CH_WIDTH * (ch))
#define DMA_IRQ_MASK(ch)	(GENMASK(7, 0) << DMA_IRQ_SHIFT(ch))

/* DMA mode */
#define DMA_SRC_MODE_SHIFT	0
#define DMA_DST_MODE_SHIFT	2
#define DMA_HANDSHAKE_MODE	0
#define DMA_WAIT_MODE		1
#define DMA_HSK_OR_WAIT_MODE	2
#define DMA_S_WAIT_D_HANDSHAKE	(DMA_WAIT_MODE << DMA_SRC_MODE_SHIFT)
#define DMA_S_HANDSHAKE_D_WAIT	(DMA_WAIT_MODE << DMA_DST_MODE_SHIFT)
#define DMA_S_WAIT_D_WAIT	(DMA_S_WAIT_D_HANDSHAKE | DMA_S_HANDSHAKE_D_WAIT)

#define AIC_DMA_BUS_WIDTH							\
	(BIT(DMA_SLAVE_BUSWIDTH_1_BYTE) | BIT(DMA_SLAVE_BUSWIDTH_2_BYTES)  |	\
	 BIT(DMA_SLAVE_BUSWIDTH_4_BYTES) | BIT(DMA_SLAVE_BUSWIDTH_8_BYTES) |	\
	 BIT(DMA_SLAVE_BUSWIDTH_16_BYTES))	\

/* dma tpye */
#define TYPE_IO_SINGLE		0
#define TYPE_BURST		1
#define TYPE_MEMORY		2
#define TYPE_MEMORYSET		3
#define TYPE_IO_FAST		4

/* task_len */
#define LINK_ADDR_40B(x)	(((x) & 0x1) >> 30)
#define LINK_WRITE_BACK(x)	(((x) & 0x1) >> 31)

#define DMA_SLAVE_DEF(_id, _burst, _width) \
	static const struct dma_slave_table aic_dma_cfg_##_id = {	\
		.id = _id,				\
		.burst = _burst,			\
		.burst_num = ARRAY_SIZE(_burst),	\
		.width = _width,			\
		.width_num = ARRAY_SIZE(_width),	\
	}
#define AIC_DMA_CFG(_id)	[_id] = &(aic_dma_cfg_##_id)

struct aic_dma_task {
    u32 link_id;
    u32 cfg1;
    u32 block_len;
    u32 src;
    u32 dst;
    u32 len;
    u32 cfg2;
    u32 p_next;
    u32 data_src;
    u32 data_dst;
    u32 mode;
    struct aic_dma_task *v_next;
};

struct aic_desc {
	dma_addr_t		plink;
	struct virt_dma_desc	vd;
	struct aic_dma_task	*vlink;
};

struct aic_pchan {
	u32 id;
	void __iomem *base;
	struct aic_vchan *vchan;
};

struct aic_vchan {
	u8 port;
	u8 irq_type;
	bool cyclic;
	bool memset;
	int memset_val;

	struct aic_pchan *pchan;
	struct virt_dma_chan vc;
	struct aic_desc	 *desc;
	struct dma_slave_config cfg;
	enum dma_status status;
};

struct dma_slave_table {
	u32 id;
	u32 burst_num;
	u32 width_num;
	const u32 *burst;
	const u32 *width;
};

struct aic_dma_inf {
	u8 nr_chans;
	u8 nr_ports;
	u8 nr_vchans;

	u32 burst_length;
	u32 addr_widths;
	const struct dma_slave_table **slave_table;
};

struct aic_dma_dev {
	void __iomem *base;
	int irq;
	u32 num_pchans;
	u32 num_vchans;
	u32 max_request;

	struct clk *clk;
	struct reset_control *reset;

	spinlock_t lock;
	struct dma_pool *pool;
	struct aic_pchan *pchans;
	struct aic_vchan *vchans;
	const struct aic_dma_inf *dma_inf;
	struct dma_device slave;
	u32 dma_bus_width;
};

static const u32 dma_width_1_byte[] = {DMA_SLAVE_BUSWIDTH_1_BYTE};
static const u32 dma_width_2_bytes[] = {DMA_SLAVE_BUSWIDTH_2_BYTES};
static const u32 dma_width_4_bytes[] = {DMA_SLAVE_BUSWIDTH_4_BYTES};
static const u32 dma_width_32_bytes[] = {DMA_SLAVE_BUSWIDTH_32_BYTES};
static const u32 dma_width_2_4_bytes[] = {DMA_SLAVE_BUSWIDTH_2_BYTES, DMA_SLAVE_BUSWIDTH_4_BYTES};
static const u32 dma_width_1_4_bytes[] = {DMA_SLAVE_BUSWIDTH_1_BYTE, DMA_SLAVE_BUSWIDTH_4_BYTES};

static const u32 dma_burst_1[] = {1};
static const u32 dma_burst_4[] = {4};
static const u32 dma_burst_8[] = {8};
static const u32 dma_burst_16[] = {16};
static const u32 dma_burst_1_8[] = {1, 8};
static const u32 dma_burst_1_4_8_16[] = {1, 4, 8, 16};
static const u32 dma_burst_2_to_18[] = {2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18};
static const u32 dma_burst_2_3[] = {2, 3};
static const u32 dma_burst_18[] = {18};

static struct device *chan2dev(struct dma_chan *chan)
{
	return &chan->dev->device;
}

/*
 * Name of the device that requested this channel, for debug messages.
 * chan->slave is valid while the channel is in use; unlike the debugfs-only
 * dbg_client_name field this also works with CONFIG_DEBUG_FS disabled.
 */
static const char *aic_dma_client_name(struct dma_chan *chan)
{
	return chan->slave ? dev_name(chan->slave) : "?";
}

static inline struct aic_dma_dev *to_aic_dma_dev(struct dma_device *d)
{
	return container_of(d, struct aic_dma_dev, slave);
}

static inline struct aic_vchan *to_aic_vchan(struct dma_chan *chan)
{
	return container_of(chan, struct aic_vchan, vc.chan);
}

static inline struct aic_desc *to_aic_desc(struct dma_async_tx_descriptor *tx)
{
	return container_of(tx, struct aic_desc, vd.tx);
}

static void *aic_dma_link_add(struct aic_dma_task *prev,
			      struct aic_dma_task *next,
			      dma_addr_t next_phy, struct aic_desc *txd)
{
	if ((!prev && !txd) || !next)
		return NULL;

	if (!prev) {
		txd->plink = next_phy;
		txd->vlink = next;
	} else {
		prev->p_next = next_phy;
		prev->v_next = next;
	}

	next->p_next = DMA_LINK_END_FLAG;
	next->v_next = NULL;

	return next;
}

static void aic_dma_free_task_chain(struct aic_dma_dev *sdev,
				    struct aic_dma_task *task,
				    dma_addr_t plink)
{
	struct aic_dma_task *next;
	dma_addr_t pnext;

	while (task) {
		next = task->v_next;
		pnext = task->p_next;
		dma_pool_free(sdev->pool, task, plink);
		task = next;
		plink = pnext;
	}
}

static size_t aic_get_chan_size(struct aic_pchan *pchan)
{
	struct aic_desc *txd = pchan->vchan->desc;
	struct aic_dma_task *task;
	size_t bytes;
	dma_addr_t pos;
	int flag = 0;

	pos = readl(pchan->base + DMA_NEXT_TASK_ADD_REG);
	bytes = readl(pchan->base + DMA_CH_TASK_BCNT_REG);

	if (pos == DMA_LINK_END_FLAG)
		return bytes;

	for (task = txd->vlink; task; task = task->v_next) {
		if (task->p_next == pos) {
			flag = 1;
			for (task = task->v_next; task; task = task->v_next)
				bytes += task->len;
			break;
		}
	}

	if (flag == 0)
		pr_warn("The next task address may not be normal.\n");

	return bytes;
}

static inline s8 convert_burst(u32 maxburst)
{
	if (maxburst == 0)
		return -EINVAL;
	if (maxburst <= 1)
		return 0;
	if (maxburst <= 4)
		return 1;
	if (maxburst <= 8)
		return 2;
	return 3;
}

static inline s8 convert_buswidth(enum dma_slave_buswidth addr_width)
{
	switch (addr_width) {
	case DMA_SLAVE_BUSWIDTH_1_BYTE:
	case DMA_SLAVE_BUSWIDTH_2_BYTES:
	case DMA_SLAVE_BUSWIDTH_4_BYTES:
	case DMA_SLAVE_BUSWIDTH_8_BYTES:
	case DMA_SLAVE_BUSWIDTH_16_BYTES:
		return ilog2(addr_width);
	default:
		return -EINVAL;
	}
}

int aic_set_param(const struct dma_slave_table *slave_table,
		  u32 *dev_maxburst, u32 *mem_maxburst,
		  enum dma_slave_buswidth *dev_addr_width,
		  enum dma_slave_buswidth *mem_addr_width)
{
	u8 j, temp_burst;
	enum dma_slave_buswidth temp_addr_width;

	if (*mem_addr_width == DMA_SLAVE_BUSWIDTH_UNDEFINED)
		*mem_addr_width = DMA_SLAVE_BUSWIDTH_16_BYTES;
	*mem_maxburst = *mem_maxburst ? *mem_maxburst : 16;
	temp_addr_width = slave_table->width[0];
	for (j = 0; j < slave_table->width_num; j++) {
		if (slave_table->width[j] == *dev_addr_width)
			temp_addr_width = slave_table->width[j];
	}
	temp_burst = slave_table->burst[0];
	for (j = 0; j < slave_table->burst_num; j++) {
		if (slave_table->burst[j] == *dev_maxburst)
			temp_burst = slave_table->burst[j];
	}
	*dev_maxburst = temp_burst;
	*dev_addr_width = temp_addr_width;

	return 0;
}

static int aic_set_burst(struct aic_dma_dev *sdev,
			 struct dma_slave_config *sconfig,
			 enum dma_transfer_direction direction, u32 *p_cfg)
{
	struct aic_vchan *vchan;
	const struct dma_slave_table *slave_table;
	enum dma_slave_buswidth src_addr_width, dst_addr_width;
	u32 src_maxburst, dst_maxburst;
	s8 src_width, dst_width, src_burst, dst_burst;

	vchan = container_of(sconfig, struct aic_vchan, cfg);
	slave_table = sdev->dma_inf->slave_table[vchan->port];
	if (!slave_table) {
		dev_err(sdev->slave.dev, "get slave table failed, port: %u\n", vchan->port);
		return -EINVAL;
	}

	if (slave_table->id != vchan->port)
		return -EINVAL;

	src_addr_width = sconfig->src_addr_width;
	dst_addr_width = sconfig->dst_addr_width;
	src_maxburst = sconfig->src_maxburst;
	dst_maxburst = sconfig->dst_maxburst;

	switch (direction) {
	case DMA_MEM_TO_DEV:
		src_addr_width = sdev->dma_bus_width;
		aic_set_param(slave_table, &dst_maxburst, &src_maxburst,
			      &dst_addr_width, &src_addr_width);
		sconfig->dst_addr_width = dst_addr_width;
		sconfig->dst_maxburst = dst_maxburst;
		break;
	case DMA_DEV_TO_MEM:
		dst_addr_width = sdev->dma_bus_width;
		aic_set_param(slave_table, &src_maxburst, &dst_maxburst,
			      &src_addr_width, &dst_addr_width);
		sconfig->src_addr_width = src_addr_width;
		sconfig->src_maxburst = src_maxburst;
		break;
	default:
		return -EINVAL;
	}

	if (!(BIT(src_addr_width) & sdev->slave.src_addr_widths))
		return -EINVAL;
	if (!(BIT(dst_addr_width) & sdev->slave.dst_addr_widths))
		return -EINVAL;
	if (!(BIT(src_maxburst) & sdev->dma_inf->burst_length))
		return -EINVAL;
	if (!(BIT(dst_maxburst) & sdev->dma_inf->burst_length))
		return -EINVAL;

	src_width = convert_buswidth(src_addr_width);
	if (src_width < 0)
		return -EINVAL;
	dst_width = convert_buswidth(dst_addr_width);
	if (dst_width < 0)
		return -EINVAL;
	dst_burst = convert_burst(dst_maxburst);
	if (dst_burst < 0)
		return -EINVAL;
	src_burst = convert_burst(src_maxburst);
	if (src_burst < 0)
		return -EINVAL;

	*p_cfg = (src_width << SRC_WIDTH_BITSHIFT) |
		 (dst_width << DST_WIDTH_BITSHIFT) |
		 (src_burst << SRC_BURST_BITSHIFT) |
		 (dst_burst << DST_BURST_BITSHIFT);

	return 0;
}

static void aic_dma_free_chan_resources(struct dma_chan *chan)
{
	struct aic_vchan *vchan = to_aic_vchan(chan);

	vchan_free_chan_resources(&vchan->vc);
}

static struct dma_async_tx_descriptor *
aic_dma_prep_dma_memset(struct dma_chan *chan, dma_addr_t dest, int value,
			size_t len, unsigned long flags)
{
	struct aic_dma_dev *sdev = to_aic_dma_dev(chan->device);
	struct aic_vchan *vchan = to_aic_vchan(chan);
	struct aic_dma_task *task;
	struct aic_desc *txd;
	char fill_pattern;
	dma_addr_t plink;
	u32 dma_bus_width;

	if (!len) {
		dev_err(chan2dev(chan), "%s len is 0\n", __func__);
		return NULL;
	}

	txd = kzalloc(sizeof(*txd), GFP_NOWAIT);
	if (!txd) {
		dev_err(chan2dev(chan), "%s malloc failed\n", __func__);
		return NULL;
	}

	task = dma_pool_alloc(sdev->pool, GFP_NOWAIT, &plink);
	if (!task) {
		dev_err(chan2dev(chan), "Failed to alloc link memory\n");
		goto err_txd_free;
	}

	if (sdev->dma_bus_width == DMA_SLAVE_BUSWIDTH_8_BYTES)
		dma_bus_width = 3;
	else
		dma_bus_width = 4;

	/* task */
	task->link_id = DMA_LINK_ID_DEF;
	task->cfg1 = (DMA_DRAM << SRC_PORT_BITSHIFT)  | (DMA_DRAM << DST_PORT_BITSHIFT)  |
		(TYPE_MEMORYSET << SRC_TYPE_BITSHIFT)  | (TYPE_MEMORYSET << DST_TYPE_BITSHIFT)  |
		(3 << SRC_BURST_BITSHIFT) | (3 << DST_BURST_BITSHIFT) |
		(dma_bus_width << SRC_WIDTH_BITSHIFT) | (dma_bus_width << DST_WIDTH_BITSHIFT);
	task->block_len = DMA_FIFO_SIZE / 2;
	task->src = dest;
	task->dst = dest;
	task->len = len;
	task->cfg2 = 0xff0000;
	task->mode = DMA_S_WAIT_D_WAIT;

	vchan->memset = true;
	fill_pattern = (char)value;
	vchan->memset_val = (fill_pattern << 24) |
			(fill_pattern << 16) |
			(fill_pattern << 8) |
			fill_pattern;

	aic_dma_link_add(NULL, task, plink, txd);

	return vchan_tx_prep(&vchan->vc, &txd->vd, flags);

err_txd_free:
	kfree(txd);
	return NULL;
}

static struct dma_async_tx_descriptor *
aic_dma_prep_dma_memcpy(struct dma_chan *chan, dma_addr_t dest, dma_addr_t src,
			size_t len, unsigned long flags)
{
	struct aic_dma_dev *sdev = to_aic_dma_dev(chan->device);
	struct aic_vchan *vchan = to_aic_vchan(chan);
	struct aic_dma_task *task;
	struct aic_desc *txd;
	dma_addr_t plink;
	u32 dma_bus_width;

	if (!len) {
		dev_err(chan2dev(chan), "%s len is 0\n", __func__);
		return NULL;
	}

	txd = kzalloc(sizeof(*txd), GFP_NOWAIT);
	if (!txd) {
		dev_err(chan2dev(chan), "%s malloc failed\n", __func__);
		return NULL;
	}

	task = dma_pool_alloc(sdev->pool, GFP_NOWAIT, &plink);
	if (!task) {
		dev_err(chan2dev(chan), "Failed to alloc link memory\n");
		goto err_txd_free;
	}

	if (sdev->dma_bus_width == DMA_SLAVE_BUSWIDTH_8_BYTES)
		dma_bus_width = 3;
	else
		dma_bus_width = 4;

	/* task */
	task->link_id = DMA_LINK_ID_DEF;
	task->cfg1 = (DMA_DRAM << SRC_PORT_BITSHIFT) | (DMA_DRAM << DST_PORT_BITSHIFT) |
		(TYPE_MEMORY << SRC_TYPE_BITSHIFT) | (TYPE_MEMORY << DST_TYPE_BITSHIFT) |
		(3 << SRC_BURST_BITSHIFT) | (3 << DST_BURST_BITSHIFT) |
		(dma_bus_width << SRC_WIDTH_BITSHIFT) | (dma_bus_width << DST_WIDTH_BITSHIFT);
	task->block_len = DMA_FIFO_SIZE / 2;
	task->src = src;
	task->dst = dest;
	task->len = len;
	task->cfg2 = 0xff0000;
	task->mode = DMA_S_WAIT_D_WAIT;

	aic_dma_link_add(NULL, task, plink, txd);

	return vchan_tx_prep(&vchan->vc, &txd->vd, flags);

err_txd_free:
	kfree(txd);
	return NULL;
}

static struct dma_async_tx_descriptor *
aic_dma_prep_slave_sg(struct dma_chan *chan, struct scatterlist *sgl,
		      unsigned int sg_len, enum dma_transfer_direction dir,
		      unsigned long flags, void *context)
{
	struct aic_dma_dev *sdev = to_aic_dma_dev(chan->device);
	struct aic_vchan *vchan = to_aic_vchan(chan);
	struct dma_slave_config *sconfig = &vchan->cfg;
	struct aic_dma_task *task, *prev = NULL;
	struct aic_desc *txd;
	struct scatterlist *sg;
	dma_addr_t plink;
	u32 ch_cfg;
	int i, ret;

	if (!sgl)
		return NULL;

	ret = aic_set_burst(sdev, sconfig, dir, &ch_cfg);
	if (ret) {
		dev_err(chan2dev(chan), "Invalid DMA configuration\n");
		return NULL;
	}

	txd = kzalloc(sizeof(*txd), GFP_NOWAIT);
	if (!txd)
		return NULL;

	for_each_sg(sgl, sg, sg_len, i) {
		task = dma_pool_alloc(sdev->pool, GFP_NOWAIT, &plink);
		if (!task) {
			dev_err(chan2dev(chan), "DMA pool alloc failed!\n");
			goto err_link_free;
		}

		task->link_id = DMA_LINK_ID_DEF;
		task->len = sg_dma_len(sg);

		if (dir == DMA_MEM_TO_DEV) {
			task->src = sg_dma_address(sg);
			task->dst = sconfig->dst_addr;
			task->block_len = sconfig->dst_addr_width
					* sconfig->dst_maxburst;
			task->cfg1 = ch_cfg;
			task->cfg1 |= (DMA_DRAM << SRC_PORT_BITSHIFT) |
				      (vchan->port << DST_PORT_BITSHIFT) |
				      (TYPE_MEMORY << SRC_TYPE_BITSHIFT);
			if (sconfig->dst_maxburst != 1)
				task->cfg1 |= (TYPE_IO_FAST << DST_TYPE_BITSHIFT);
			else
				task->cfg1 |= (TYPE_IO_SINGLE << DST_TYPE_BITSHIFT);
			task->cfg2 = 0xff0000;
			task->mode = DMA_S_WAIT_D_HANDSHAKE;
		} else {
			task->src = sconfig->src_addr;
			task->dst = sg_dma_address(sg);
			task->block_len = sconfig->src_addr_width
					* sconfig->src_maxburst;
			task->cfg1 = ch_cfg;
			task->cfg1 |= (DMA_DRAM << DST_PORT_BITSHIFT) |
				      (vchan->port << SRC_PORT_BITSHIFT) |
				      (TYPE_MEMORY << DST_TYPE_BITSHIFT);
			if (sconfig->src_maxburst != 1)
				task->cfg1 |= (TYPE_IO_FAST << SRC_TYPE_BITSHIFT);
			else
				task->cfg1 |= (TYPE_IO_SINGLE << SRC_TYPE_BITSHIFT) ;

			task->cfg2 = 0xff0000;
			task->mode = DMA_S_HANDSHAKE_D_WAIT;
		}

		prev = aic_dma_link_add(prev, task, plink, txd);
	}

	return vchan_tx_prep(&vchan->vc, &txd->vd, flags);

err_link_free:
	aic_dma_free_task_chain(sdev, txd->vlink, txd->plink);
	kfree(txd);
	return NULL;
}

static struct dma_async_tx_descriptor *
aic_dma_prep_dma_cyclic(struct dma_chan *chan, dma_addr_t buf_addr,
			size_t buf_len, size_t period_len,
			enum dma_transfer_direction dir, unsigned long flags)
{
	struct aic_dma_dev *sdev = to_aic_dma_dev(chan->device);
	struct aic_vchan *vchan = to_aic_vchan(chan);
	struct dma_slave_config *sconfig = &vchan->cfg;
	struct aic_dma_task *task, *prev = NULL;
	struct aic_desc *txd;
	dma_addr_t plink;
	u32 ch_cfg;
	unsigned int i, periods = buf_len / period_len;
	int ret;

	ret = aic_set_burst(sdev, sconfig, dir, &ch_cfg);
	if (ret) {
		dev_err(chan2dev(chan), "Invalid DMA configuration\n");
		return NULL;
	}

	txd = kzalloc(sizeof(*txd), GFP_NOWAIT);
	if (!txd) {
		dev_err(chan2dev(chan), "%s malloc failed\n", __func__);
		return NULL;
	}

	for (i = 0; i < periods; i++) {
		task = dma_pool_alloc(sdev->pool, GFP_NOWAIT, &plink);
		if (!task) {
			dev_err(chan2dev(chan), "Failed to alloc memory\n");
			goto err_link_free;
		}

		task->link_id = DMA_LINK_ID_DEF;
		task->len = period_len;

		if (dir == DMA_MEM_TO_DEV) {
			task->src = buf_addr + period_len * i;
			task->dst = sconfig->dst_addr;
			task->block_len = sconfig->dst_addr_width
					* sconfig->dst_maxburst;
			task->cfg1 = ch_cfg;
			task->cfg1 |= (DMA_DRAM << SRC_PORT_BITSHIFT) |
				       (vchan->port << DST_PORT_BITSHIFT) |
				       (TYPE_MEMORY << SRC_TYPE_BITSHIFT) |
				       (TYPE_IO_SINGLE << DST_TYPE_BITSHIFT);
			task->cfg2 = 0xff0000;
			task->mode = DMA_S_WAIT_D_HANDSHAKE;
		} else {
			task->src = sconfig->src_addr;
			task->dst = buf_addr + period_len * i;
			task->block_len = sconfig->src_addr_width
					* sconfig->src_maxburst;
			task->cfg1 = ch_cfg;
			task->cfg1 |= (DMA_DRAM << DST_PORT_BITSHIFT) |
				       (vchan->port << SRC_PORT_BITSHIFT) |
				       (TYPE_IO_SINGLE << SRC_TYPE_BITSHIFT) |
				       (TYPE_MEMORY << DST_TYPE_BITSHIFT);
			task->cfg2 = 0xff0000;
			task->mode = DMA_S_HANDSHAKE_D_WAIT;
		}

		prev = aic_dma_link_add(prev, task, plink, txd);
	}

	/* build a cyclic list */
	prev->p_next = txd->plink;

	vchan->cyclic = true;

	return vchan_tx_prep(&vchan->vc, &txd->vd, flags);

err_link_free:
	aic_dma_free_task_chain(sdev, txd->vlink, txd->plink);
	kfree(txd);
	return NULL;
}

static int aic_dma_config(struct dma_chan *chan,
			  struct dma_slave_config *config)
{
	struct aic_vchan *vchan = to_aic_vchan(chan);

	memcpy(&vchan->cfg, config, sizeof(*config));

	return 0;
}

/* DMA CTL2 */
static int aic_dma_pause(struct dma_chan *chan)
{
	struct aic_vchan *vchan = to_aic_vchan(chan);
	struct aic_pchan *pchan = vchan->pchan;
	u32 val;

	if (pchan) {
		/* pause the physical channel */
		val = readl(pchan->base + DMA_CH_CTL2_REG);
		val |= (1 << 1);
		writel(val, pchan->base + DMA_CH_CTL2_REG);
		vchan->status = DMA_PAUSED;
	}

	return 0;
}

static int aic_dma_resume(struct dma_chan *chan)
{
	struct aic_vchan *vchan = to_aic_vchan(chan);
	struct aic_pchan *pchan = vchan->pchan;
	u32 val;

	if (pchan) {
		val = readl(pchan->base + DMA_CH_CTL2_REG);
		val &= ~(1 << 1);
		writel(val, pchan->base + DMA_CH_CTL2_REG);
		vchan->status = DMA_IN_PROGRESS;
	}

	return 0;
}

static enum dma_status aic_dma_tx_status(struct dma_chan *chan,
					 dma_cookie_t cookie,
					 struct dma_tx_state *state)
{
	struct aic_vchan *vchan = to_aic_vchan(chan);
	struct aic_pchan *pchan = vchan->pchan;
	struct aic_dma_task *task;
	struct virt_dma_desc *vd;
	struct aic_desc *txd;
	enum dma_status ret;
	unsigned long flags;
	size_t bytes = 0;

	ret = dma_cookie_status(chan, cookie, state);
	if (ret == DMA_COMPLETE || !state)
		return ret;

	spin_lock_irqsave(&vchan->vc.lock, flags);

	vd = vchan_find_desc(&vchan->vc, cookie);

	if (vd) {
		txd = to_aic_desc(&vd->tx);
		for (task = txd->vlink; task != NULL; task = task->v_next)
			bytes += task->len;
	} else if (!pchan || !vchan->desc) {
		bytes = 0;
	} else {
		bytes = aic_get_chan_size(pchan);
	}

	spin_unlock_irqrestore(&vchan->vc.lock, flags);

	dma_set_residue(state, bytes);

	return ret;
}

static bool aic_dma_reset_stuck(struct aic_dma_dev *sdev)
{
	int i;

	for (i = 0; i < sdev->num_pchans; i++) {
		if (!(readl(sdev->pchans[i].base + DMA_CH_CTL2_REG) &
		      DMA_CH_ABANDON))
			return false;
	}

	dev_err(sdev->slave.dev, "all channels stuck, reset dma module\n");
	reset_control_assert(sdev->reset);
	udelay(10);
	reset_control_deassert(sdev->reset);

	return true;
}

static int aic_dma_terminate_all(struct dma_chan *chan)
{
	struct aic_dma_dev *sdev = to_aic_dma_dev(chan->device);
	struct aic_vchan *vchan = to_aic_vchan(chan);
	struct aic_pchan *pchan = vchan->pchan;
	unsigned long flags;
	LIST_HEAD(head);

	spin_lock_irqsave(&vchan->vc.lock, flags);

	if (vchan->cyclic) {
		vchan->cyclic = false;
		if (pchan && vchan->desc) {
			struct virt_dma_desc *vd = &vchan->desc->vd;
			vchan_terminate_vdesc(vd);
			vchan->desc = NULL;
		}
	}

	vchan_get_all_descriptors(&vchan->vc, &head);

	if (pchan) {
		writel(0x4, pchan->base + DMA_CH_CTL2_REG); /* discard list */
		writel(0x0, pchan->base + DMA_CH_CTL1_REG); /* disable channel */

		/* the running non-cyclic desc was unlinked from the
		 * vchan queues by start_desc  */
		if (vchan->desc) {
			list_add_tail(&vchan->desc->vd.node, &head);
			vchan->desc = NULL;
		}

		vchan->pchan = NULL;
		vchan->desc = NULL;
		vchan->memset = false;
		pchan->vchan = NULL;
	}

	spin_unlock_irqrestore(&vchan->vc.lock, flags);

	vchan_dma_desc_free_list(&vchan->vc, &head);

	/* reset if stuck */
	aic_dma_reset_stuck(sdev);

	return 0;
}

static void aic_dma_free_desc(struct virt_dma_desc *vd)
{
	struct aic_desc *txd = to_aic_desc(&vd->tx);
	struct aic_dma_dev *sdev = to_aic_dma_dev(vd->tx.chan->device);

	if (unlikely(!txd))
		return;

	aic_dma_free_task_chain(sdev, txd->vlink, txd->plink);
	kfree(txd);
}

static struct dma_chan *aic_dma_of_xlate(struct of_phandle_args *dma_spec,
					 struct of_dma *ofdma)
{
	struct aic_dma_dev *sdev = ofdma->of_dma_data;
	struct aic_vchan *vchan;
	struct dma_chan *chan;
	u8 port = dma_spec->args[0];

	if (port >= sdev->max_request) {
		dev_err(sdev->slave.dev, "dmas config error!\n");
		return NULL;
	}

	chan = dma_get_any_slave_channel(&sdev->slave);
	if (!chan) {
		dev_err(sdev->slave.dev, "try allocate DMA chan failed!\n");
		return NULL;
	}

	vchan = to_aic_vchan(chan);
	vchan->port = port;

	return chan;
}

static int aic_dma_start_desc(struct aic_vchan *vchan,
			      struct virt_dma_desc *desc)
{
	struct aic_dma_dev *sdev = to_aic_dma_dev(vchan->vc.chan.device);
	struct aic_pchan *pchan = vchan->pchan;
	u32 irq_reg, irq_offset, val;

	if (unlikely(readl(pchan->base + DMA_CH_CTL1_REG)))  {
		dev_err(sdev->slave.dev, "ch%d is busy already!", pchan->id);
		return -EBUSY;
	}

	list_del(&desc->node);

	vchan->desc = to_aic_desc(&desc->tx);
	WARN_ON(!vchan->desc);
	vchan->status = DMA_IN_PROGRESS;

	vchan->irq_type = vchan->cyclic ? DMA_IRQ_ONE_TASK : DMA_IRQ_LINK_TASK;
	vchan->irq_type |= DMA_IRQ_ID_ERR | DMA_IRQ_ADDR_ERR | DMA_IRQ_RD_AHB_ERR |
					   DMA_IRQ_WT_AHB_ERR | DMA_IRQ_WT_AXI_ERR;

	/* memset */
	if (vchan->memset)
		writel(vchan->memset_val, pchan->base + DMA_CH_MEM_SET_REG);

	 /* get channel & enable irq */
	irq_reg = pchan->id / DMA_IRQ_CHAN_NUM;
	irq_offset = pchan->id % DMA_IRQ_CHAN_NUM;
	val = readl(sdev->base + DMA_IRQ_EN_REG(irq_reg));
	val &= ~((DMA_IRQ_HALF_TASK | DMA_IRQ_ONE_TASK | DMA_IRQ_LINK_TASK) <<
			(irq_offset * DMA_IRQ_CH_WIDTH));
	val |= vchan->irq_type << (irq_offset * DMA_IRQ_CH_WIDTH);

	writel(val, sdev->base + DMA_IRQ_EN_REG(irq_reg));
	writel(vchan->desc->plink, pchan->base + DMA_CH_TASK_ADD1_REG);	/* next task */
	writel(0x00, pchan->base + DMA_CH_CTL2_REG); /* task resume */
	writel(0x01, pchan->base + DMA_CH_CTL1_REG); /* channel enable */
	dev_dbg(sdev->slave.dev, "%s() Start ch%d[%s]: IRQ %#x, mode %#x, len %d\n", __func__,
		pchan->id, aic_dma_client_name(&vchan->vc.chan),
		vchan->irq_type, vchan->desc->vlink->mode,
		vchan->desc->vlink->len);
	return 0;
}

static void aic_dma_xfer(struct aic_dma_dev *sdev, struct aic_vchan *vchan)
{
	struct aic_pchan *pchan = vchan->pchan;
	struct virt_dma_desc *desc = vchan_next_desc(&vchan->vc);
	unsigned int i, found = 0;
	unsigned long flags;

	spin_lock_irqsave(&sdev->lock, flags);
	if (!desc) {
		/* no request available, free the physical channel */
		dev_dbg(sdev->slave.dev, "%s() - Free ch%d[%s]\n", __func__,
			pchan->id, aic_dma_client_name(&vchan->vc.chan));
		vchan->desc = NULL;
		vchan->pchan = NULL;
		pchan->vchan = NULL;
		spin_unlock_irqrestore(&sdev->lock, flags);
		return;
	}

	if (pchan) {
		dev_dbg(sdev->slave.dev, "%s() - ch%d[%s] maybe has next desc\n", __func__,
			pchan->id, aic_dma_client_name(&vchan->vc.chan));
		aic_dma_start_desc(vchan, desc);
		spin_unlock_irqrestore(&sdev->lock, flags);
		return;
	}

	/* Need allocate physical channel for the vchan */
	for (i = first_phy_chan; i < sdev->num_pchans; i++) {
		pchan = &sdev->pchans[i];

		/* If the pchan is busy */
		if (pchan->vchan || readl(pchan->base + DMA_CH_CTL1_REG) & DMA_CH_ENABLE)
			continue;

		if (debug)
			dev_info(sdev->slave.dev, "Allocate physical ch%d/%d for %s\n",
				 pchan->id, sdev->num_pchans, aic_dma_client_name(&vchan->vc.chan));

		pchan->vchan = vchan;
		vchan->pchan = pchan;
		aic_dma_start_desc(vchan, desc);
		found = 1;
		break;
	}
	spin_unlock_irqrestore(&sdev->lock, flags);

	if (!found) {
		if (aic_dma_reset_stuck(sdev)) {
			spin_lock_irqsave(&sdev->lock, flags);
			for (i = first_phy_chan; i < sdev->num_pchans; i++) {
				pchan = &sdev->pchans[i];
				pchan->vchan = vchan;
				vchan->pchan = pchan;
				aic_dma_start_desc(vchan, desc);
				found = 1;
				break;
			}
			spin_unlock_irqrestore(&sdev->lock, flags);
		}

		if (!found)
			dev_err(sdev->slave.dev, "No DMA chan is available!\n");
	}
}

static void aic_dma_issue_pending(struct dma_chan *chan)
{
	struct aic_dma_dev *sdev = to_aic_dma_dev(chan->device);
	struct aic_vchan *vchan = to_aic_vchan(chan);
	unsigned long flags;

	dev_dbg(sdev->slave.dev, "%s() - issue %s\n", __func__, aic_dma_client_name(chan));
	spin_lock_irqsave(&vchan->vc.lock, flags);

	if (vchan_issue_pending(&vchan->vc)) {
		if (!vchan->desc)
			aic_dma_xfer(sdev, vchan);
		else
			dev_info(sdev->slave.dev, "%s has desc already!\n",
				 aic_dma_client_name(chan));
	}

	spin_unlock_irqrestore(&vchan->vc.lock, flags);
}

static inline void aic_kill_tasklet(struct aic_dma_dev *sdev)
{
	int i;
	/* disable all channel irq */
	for (i = 0; i <= (sdev->num_pchans - 1) / DMA_IRQ_CHAN_NUM; i++)
		writel(1, sdev->base + DMA_IRQ_DIS_REG(i));

	devm_free_irq(sdev->slave.dev, sdev->irq, sdev);
}

static inline void aic_dma_free(struct aic_dma_dev *sdev)
{
	int i;

	for (i = 0; i < sdev->num_vchans; i++) {
		struct aic_vchan *vchan = &sdev->vchans[i];

		list_del(&vchan->vc.chan.device_node);
		tasklet_kill(&vchan->vc.task);
	}
}

static irqreturn_t aic_dma_interrupt(int irq, void *dev_id)
{
	struct aic_dma_dev *sdev = dev_id;
	struct aic_pchan *pchan;
	struct aic_vchan *vchan;
	int i, j, base, cnt;
	u32 status;

	for (i = 0; i <= (sdev->num_pchans - 1) / DMA_IRQ_CHAN_NUM; i++) {
		/* only the channels of this group really exist */
		base = i * DMA_IRQ_CHAN_NUM;
		cnt = min(DMA_IRQ_CHAN_NUM, sdev->num_pchans - base);

		status = readl(sdev->base + DMA_IRQ_STA_REG(i));
		if (!status)
			continue;

		writel(status, sdev->base + DMA_IRQ_STA_REG(i));
		dev_dbg(sdev->slave.dev, "Group%d: IRQ status: %#x\n", i, status);

		for (j = 0; j < cnt; j++) {
			pchan = &sdev->pchans[base + j];
			if (!(status & DMA_IRQ_MASK(j)))
				continue;

			vchan = pchan->vchan;
			if (unlikely(!vchan || !vchan->desc)) {
				dev_warn(sdev->slave.dev, "ch%d has no task (%#x)\n",
					 pchan->id, status);
				continue;
			}

			/* Only care the IRQ type wanted */
			if (!((status >> DMA_IRQ_SHIFT(j)) & vchan->irq_type))
				continue;

			if (vchan->cyclic) {
				vchan_cyclic_callback(&vchan->desc->vd);
			} else {
				spin_lock(&vchan->vc.lock);
				vchan_cookie_complete(&vchan->desc->vd);

				spin_lock(&sdev->lock);
				vchan->status = DMA_COMPLETE;
				vchan->desc = NULL;
				vchan->memset = false;
				spin_unlock(&sdev->lock);

				/* Try the next descriptor(if available) */
				aic_dma_xfer(sdev, vchan);
				spin_unlock(&vchan->vc.lock);
			}
		}
	}

	return IRQ_HANDLED;
}

static int aic_dma_probe(struct platform_device *pdev)
{
	int ret, i;
	struct resource *res;
	struct aic_dma_dev *sdev;
	u32 nr_chan, addr_width;

	sdev = devm_kzalloc(&pdev->dev, sizeof(*sdev), GFP_KERNEL);
	if (!sdev) {
		dev_err(&pdev->dev, "malloc failed!\n");
		return -ENOMEM;
	}

	sdev->dma_inf = of_device_get_match_data(&pdev->dev);
	if (!sdev->dma_inf) {
		dev_err(&pdev->dev, "no match data!\n");
		return -ENODEV;
	}

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	sdev->base = devm_ioremap_resource(&pdev->dev, res);
	if (IS_ERR(sdev->base)) {
		dev_err(&pdev->dev, "ioremap failed!\n");
		return PTR_ERR(sdev->base);
	}

	sdev->irq = platform_get_irq(pdev, 0);
	if (sdev->irq < 0) {
		dev_err(&pdev->dev, "interrupts not configured!\n");
		return sdev->irq;
	}

	sdev->num_pchans = sdev->dma_inf->nr_chans;
	if (!device_property_read_u32(&pdev->dev, "aic,dma_chan_num", &nr_chan))
		sdev->num_pchans = nr_chan;

	if (!device_property_read_u32(&pdev->dev, "aic,dma_bus_width", &addr_width))
		sdev->dma_bus_width = addr_width;
	else
		sdev->dma_bus_width = DMA_SLAVE_BUSWIDTH_16_BYTES;

	for (i = 0; i <= (sdev->num_pchans - 1) / DMA_IRQ_CHAN_NUM; i++)
		writel(1, sdev->base + DMA_IRQ_DIS_REG(i));

	sdev->clk = devm_clk_get(&pdev->dev, NULL);
	if (IS_ERR(sdev->clk)) {
		dev_err(&pdev->dev, "clocks not configured!\n");
		return PTR_ERR(sdev->clk);
	}

	sdev->reset = devm_reset_control_get(&pdev->dev, NULL);
	if (IS_ERR(sdev->reset)) {
		dev_err(&pdev->dev, "resets not configured!\n");
		return PTR_ERR(sdev->reset);
	}

	sdev->pool = dmam_pool_create(dev_name(&pdev->dev), &pdev->dev,
				      sizeof(struct aic_dma_task), 4, 0);
	if (!sdev->pool) {
		dev_err(&pdev->dev, "DMA pool create failed!\n");
		return -ENOMEM;
	}

	platform_set_drvdata(pdev, sdev);
	spin_lock_init(&sdev->lock);

	sdev->slave.dev = &pdev->dev;
	sdev->slave.copy_align = DMAENGINE_ALIGN_4_BYTES;
	sdev->slave.src_addr_widths = AIC_DMA_BUS_WIDTH;
	sdev->slave.dst_addr_widths = AIC_DMA_BUS_WIDTH;
	sdev->slave.directions = BIT(DMA_DEV_TO_MEM) | BIT(DMA_MEM_TO_DEV);
	sdev->slave.residue_granularity = DMA_RESIDUE_GRANULARITY_BURST;

	INIT_LIST_HEAD(&sdev->slave.channels);

	dma_cap_set(DMA_PRIVATE, sdev->slave.cap_mask);
	dma_cap_set(DMA_MEMCPY, sdev->slave.cap_mask);
	dma_cap_set(DMA_MEMSET, sdev->slave.cap_mask);
	dma_cap_set(DMA_SLAVE, sdev->slave.cap_mask);
	dma_cap_set(DMA_CYCLIC, sdev->slave.cap_mask);

	sdev->slave.device_free_chan_resources = aic_dma_free_chan_resources;
	sdev->slave.device_prep_dma_memcpy = aic_dma_prep_dma_memcpy;
	sdev->slave.device_prep_dma_memset = aic_dma_prep_dma_memset;
	sdev->slave.device_prep_slave_sg = aic_dma_prep_slave_sg;
	sdev->slave.device_prep_dma_cyclic = aic_dma_prep_dma_cyclic;

	sdev->slave.device_config = aic_dma_config;
	sdev->slave.device_pause = aic_dma_pause;
	sdev->slave.device_resume = aic_dma_resume;
	sdev->slave.device_terminate_all = aic_dma_terminate_all;
	sdev->slave.device_tx_status = aic_dma_tx_status;
	sdev->slave.device_issue_pending = aic_dma_issue_pending;

	sdev->num_vchans = sdev->dma_inf->nr_vchans;
	sdev->max_request = sdev->dma_inf->nr_ports;

	sdev->pchans = devm_kcalloc(&pdev->dev, sdev->num_pchans,
				    sizeof(struct aic_pchan), GFP_KERNEL);
	if (!sdev->pchans) {
		dev_err(&pdev->dev, "malloc failed!\n");
		return -ENOMEM;
	}

	sdev->vchans = devm_kcalloc(&pdev->dev, sdev->num_vchans,
				    sizeof(struct aic_vchan), GFP_KERNEL);
	if (!sdev->vchans) {
		dev_err(&pdev->dev, "malloc failed!\n");
		return -ENOMEM;
	}

	for (i = 0; i < sdev->num_pchans; i++) {
		struct aic_pchan *pchan = &sdev->pchans[i];

		pchan->id = i;
		pchan->base = sdev->base + 0x100 + i * 0x80;
	}

	for (i = 0; i < sdev->num_vchans; i++) {
		struct aic_vchan *vchan = &sdev->vchans[i];

		vchan->vc.desc_free = aic_dma_free_desc;
		if (i < sdev->num_vchans) {
			vchan_init(&vchan->vc, &sdev->slave);
			continue;
		}
	}

	ret = clk_prepare_enable(sdev->clk);
	if (ret) {
		dev_err(&pdev->dev, "enable clk failed!\n");
		goto err_chan_free;
	}

	ret = reset_control_deassert(sdev->reset);
	if (ret) {
		dev_err(&pdev->dev, "reset dassert failed!\n");
		goto err_clk_disable;
	}

	ret = devm_request_irq(&pdev->dev, sdev->irq, aic_dma_interrupt, 0,
			       dev_name(&pdev->dev), sdev);
	if (ret) {
		dev_err(&pdev->dev, "Cannot request IRQ\n");
		goto err_reset_assert;
	}

	ret = dma_async_device_register(&sdev->slave);
	if (ret) {
		dev_warn(&pdev->dev, "register DMA device failed\n");
		goto err_irq_disable;
	}

	ret = of_dma_controller_register(pdev->dev.of_node, aic_dma_of_xlate,
					 sdev);
	if (ret) {
		dev_err(&pdev->dev, "dma register failed!\n");
		goto err_dma_unregister;
	}
	dev_info(&pdev->dev, "ArtInChip DMA loaded");

	return 0;

err_dma_unregister:
	dma_async_device_unregister(&sdev->slave);
err_irq_disable:
	aic_kill_tasklet(sdev);
err_reset_assert:
	reset_control_assert(sdev->reset);
err_clk_disable:
	clk_disable_unprepare(sdev->clk);
err_chan_free:
	aic_dma_free(sdev);
	return ret;
}

static int aic_dma_remove(struct platform_device *pdev)
{
	struct aic_dma_dev *sdev = platform_get_drvdata(pdev);

	of_dma_controller_free(pdev->dev.of_node);
	dma_async_device_unregister(&sdev->slave);

	aic_kill_tasklet(sdev);

	clk_disable_unprepare(sdev->clk);
	reset_control_assert(sdev->reset);

	aic_dma_free(sdev);

	return 0;
}

#ifdef CONFIG_PM
static int aic_dma_suspend_late(struct device *dev)
{
	struct aic_dma_dev *sdev = dev_get_drvdata(dev);

	clk_disable_unprepare(sdev->clk);
	reset_control_assert(sdev->reset);

	return 0;
}

static int aic_dma_resume_early(struct device *dev)
{
	struct aic_dma_dev *sdev = dev_get_drvdata(dev);

	clk_prepare_enable(sdev->clk);
	reset_control_deassert(sdev->reset);

	return 0;
}

static const struct dev_pm_ops aic_dma_pm_ops = {
	.suspend_late	= aic_dma_suspend_late,
	.resume_early	= aic_dma_resume_early,
};
#endif

/*                 ID                 burst            witdh(byte) */
DMA_SLAVE_DEF(DMA_R_XPWM0,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_R_XPWM1,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_R_XPWM2,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_R_XPWM3,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_R_I2C0,	dma_burst_1_4_8_16,	dma_width_2_bytes);
DMA_SLAVE_DEF(DMA_R_I2C1,	dma_burst_1_4_8_16,	dma_width_2_bytes);
DMA_SLAVE_DEF(DMA_R_UART0,	dma_burst_1_4_8_16,	dma_width_1_byte);
DMA_SLAVE_DEF(DMA_R_UART1,	dma_burst_1_4_8_16,	dma_width_1_byte);
DMA_SLAVE_DEF(DMA_R_CANFD0_00,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_R_CANFD0_01,	dma_burst_2_to_18,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_R_CANFD0_02,	dma_burst_18,		dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_R_CANFD0_03,	dma_burst_18,		dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_R_CANFD0_04,	dma_burst_2_3,		dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_R_CANFD1_00,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_R_CANFD1_01,	dma_burst_2_to_18,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_R_CANFD1_02,	dma_burst_18,		dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_R_CANFD1_03,	dma_burst_18,		dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_R_CANFD1_04,	dma_burst_2_3,		dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_R_SPI,	dma_burst_1_4_8_16,	dma_width_1_4_bytes);
DMA_SLAVE_DEF(DMA_CANFD0_00,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_CANFD0_01,	dma_burst_2_to_18,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_CANFD0_02,	dma_burst_18,		dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_CANFD0_03,	dma_burst_18,		dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_CANFD0_04,	dma_burst_2_3,		dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_CANFD1_00,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_CANFD1_01,	dma_burst_2_to_18,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_CANFD1_02,	dma_burst_18,		dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_CANFD1_03,	dma_burst_18,		dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_CANFD1_04,	dma_burst_2_3,		dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_I2C0,		dma_burst_1_4_8_16,	dma_width_2_bytes);
DMA_SLAVE_DEF(DMA_I2C1,		dma_burst_1_4_8_16,	dma_width_2_bytes);
DMA_SLAVE_DEF(DMA_I2C2,		dma_burst_1_4_8_16,	dma_width_2_bytes);
DMA_SLAVE_DEF(DMA_I2C3,		dma_burst_1_4_8_16,	dma_width_2_bytes);
DMA_SLAVE_DEF(DMA_UART0,	dma_burst_1_4_8_16,	dma_width_1_byte);
DMA_SLAVE_DEF(DMA_UART1,	dma_burst_1_4_8_16,	dma_width_1_byte);
DMA_SLAVE_DEF(DMA_UART2,	dma_burst_1_4_8_16,	dma_width_1_byte);
DMA_SLAVE_DEF(DMA_UART3,	dma_burst_1_4_8_16,	dma_width_1_byte);
DMA_SLAVE_DEF(DMA_UART4,	dma_burst_1_4_8_16,	dma_width_1_byte);
DMA_SLAVE_DEF(DMA_UART5,	dma_burst_1_4_8_16,	dma_width_1_byte);
DMA_SLAVE_DEF(DMA_UART6,	dma_burst_1_4_8_16,	dma_width_1_byte);
DMA_SLAVE_DEF(DMA_UART7,	dma_burst_1_4_8_16,	dma_width_1_byte);
DMA_SLAVE_DEF(DMA_PBUS,		dma_burst_1_4_8_16,	dma_width_1_byte);
DMA_SLAVE_DEF(DMA_SPI0,		dma_burst_1_4_8_16,	dma_width_1_4_bytes);
DMA_SLAVE_DEF(DMA_SPI1,		dma_burst_1_4_8_16,	dma_width_1_4_bytes);
DMA_SLAVE_DEF(DMA_SPI2,		dma_burst_1_4_8_16,	dma_width_1_4_bytes);
DMA_SLAVE_DEF(DMA_SPI3,		dma_burst_1_4_8_16,	dma_width_1_4_bytes);
DMA_SLAVE_DEF(DMA_XPWM0,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_XPWM1,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_XPWM2,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_XPWM3,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_XPWM4,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_XPWM5,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_XPWM6,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_XPWM7,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_EPWM0,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_EPWM1,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_EPWM2,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_EPWM3,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_EPWM4,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_EPWM5,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_RTP,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_GPAI0,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_GPAI1,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_GPAI2,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_GPAI3,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_GPAI4,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_GPAI5,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_GPAI6,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_GPAI7,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_GPAI8,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_GPAI9,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_GPAI10,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_GPAI11,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_GPAI12,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_GPAI13,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_GPAI14,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_GPAI15,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_GPAI16,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_GPAI17,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_GPAI18,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_GPAI19,	dma_burst_1_4_8_16,	dma_width_4_bytes);
DMA_SLAVE_DEF(DMA_AUDIO_DMIC,	dma_burst_1_4_8_16,	dma_width_2_4_bytes);
DMA_SLAVE_DEF(DMA_AUDIO_ADC,		dma_burst_1_4_8_16,	dma_width_2_4_bytes);
DMA_SLAVE_DEF(DMA_I2S0,		dma_burst_1_4_8_16,	dma_width_2_4_bytes);
DMA_SLAVE_DEF(DMA_I2S1,		dma_burst_1_4_8_16,	dma_width_2_4_bytes);
DMA_SLAVE_DEF(DMA_I2S2,		dma_burst_1_4_8_16,	dma_width_2_4_bytes);
DMA_SLAVE_DEF(DMA_SAI0,		dma_burst_1_4_8_16,	dma_width_2_4_bytes);
DMA_SLAVE_DEF(DMA_SAI1,		dma_burst_1_4_8_16,	dma_width_2_4_bytes);
DMA_SLAVE_DEF(DMA_SAI2,		dma_burst_1_4_8_16,	dma_width_2_4_bytes);
DMA_SLAVE_DEF(DMA_SAI3,		dma_burst_1_4_8_16,	dma_width_2_4_bytes);
DMA_SLAVE_DEF(DMA_CAP0,		dma_burst_1_4_8_16,	dma_width_2_4_bytes);
DMA_SLAVE_DEF(DMA_CAP1,		dma_burst_1_4_8_16,	dma_width_2_4_bytes);
DMA_SLAVE_DEF(DMA_CAP2,		dma_burst_1_4_8_16,	dma_width_2_4_bytes);

static const struct dma_slave_table *aic_dma_slave_table[AIC_DMA_PORTS] = {
	AIC_DMA_CFG(DMA_R_XPWM0),
	AIC_DMA_CFG(DMA_R_XPWM1),
	AIC_DMA_CFG(DMA_R_XPWM2),
	AIC_DMA_CFG(DMA_R_XPWM3),
	AIC_DMA_CFG(DMA_R_I2C0),
	AIC_DMA_CFG(DMA_R_I2C1),
	AIC_DMA_CFG(DMA_R_UART0),
	AIC_DMA_CFG(DMA_R_UART1),
	AIC_DMA_CFG(DMA_R_CANFD0_00),
	AIC_DMA_CFG(DMA_R_CANFD0_01),
	AIC_DMA_CFG(DMA_R_CANFD0_02),
	AIC_DMA_CFG(DMA_R_CANFD0_03),
	AIC_DMA_CFG(DMA_R_CANFD0_04),
	AIC_DMA_CFG(DMA_R_CANFD1_00),
	AIC_DMA_CFG(DMA_R_CANFD1_01),
	AIC_DMA_CFG(DMA_R_CANFD1_02),
	AIC_DMA_CFG(DMA_R_CANFD1_03),
	AIC_DMA_CFG(DMA_R_CANFD1_04),
	AIC_DMA_CFG(DMA_R_SPI),
	AIC_DMA_CFG(DMA_CANFD0_00),
	AIC_DMA_CFG(DMA_CANFD0_01),
	AIC_DMA_CFG(DMA_CANFD0_02),
	AIC_DMA_CFG(DMA_CANFD0_03),
	AIC_DMA_CFG(DMA_CANFD0_04),
	AIC_DMA_CFG(DMA_CANFD1_00),
	AIC_DMA_CFG(DMA_CANFD1_01),
	AIC_DMA_CFG(DMA_CANFD1_02),
	AIC_DMA_CFG(DMA_CANFD1_03),
	AIC_DMA_CFG(DMA_CANFD1_04),
	AIC_DMA_CFG(DMA_I2C0),
	AIC_DMA_CFG(DMA_I2C1),
	AIC_DMA_CFG(DMA_I2C2),
	AIC_DMA_CFG(DMA_I2C3),
	AIC_DMA_CFG(DMA_UART0),
	AIC_DMA_CFG(DMA_UART1),
	AIC_DMA_CFG(DMA_UART2),
	AIC_DMA_CFG(DMA_UART3),
	AIC_DMA_CFG(DMA_UART4),
	AIC_DMA_CFG(DMA_UART5),
	AIC_DMA_CFG(DMA_UART6),
	AIC_DMA_CFG(DMA_UART7),
	AIC_DMA_CFG(DMA_PBUS),
	AIC_DMA_CFG(DMA_SPI0),
	AIC_DMA_CFG(DMA_SPI1),
	AIC_DMA_CFG(DMA_SPI2),
	AIC_DMA_CFG(DMA_SPI3),
	AIC_DMA_CFG(DMA_XPWM0),
	AIC_DMA_CFG(DMA_XPWM1),
	AIC_DMA_CFG(DMA_XPWM2),
	AIC_DMA_CFG(DMA_XPWM3),
	AIC_DMA_CFG(DMA_XPWM4),
	AIC_DMA_CFG(DMA_XPWM5),
	AIC_DMA_CFG(DMA_XPWM6),
	AIC_DMA_CFG(DMA_XPWM7),
	AIC_DMA_CFG(DMA_EPWM0),
	AIC_DMA_CFG(DMA_EPWM1),
	AIC_DMA_CFG(DMA_EPWM2),
	AIC_DMA_CFG(DMA_EPWM3),
	AIC_DMA_CFG(DMA_EPWM4),
	AIC_DMA_CFG(DMA_EPWM5),
	AIC_DMA_CFG(DMA_RTP),
	AIC_DMA_CFG(DMA_GPAI0),
	AIC_DMA_CFG(DMA_GPAI1),
	AIC_DMA_CFG(DMA_GPAI2),
	AIC_DMA_CFG(DMA_GPAI3),
	AIC_DMA_CFG(DMA_GPAI4),
	AIC_DMA_CFG(DMA_GPAI5),
	AIC_DMA_CFG(DMA_GPAI6),
	AIC_DMA_CFG(DMA_GPAI7),
	AIC_DMA_CFG(DMA_GPAI8),
	AIC_DMA_CFG(DMA_GPAI9),
	AIC_DMA_CFG(DMA_GPAI10),
	AIC_DMA_CFG(DMA_GPAI11),
	AIC_DMA_CFG(DMA_GPAI12),
	AIC_DMA_CFG(DMA_GPAI13),
	AIC_DMA_CFG(DMA_GPAI14),
	AIC_DMA_CFG(DMA_GPAI15),
	AIC_DMA_CFG(DMA_GPAI16),
	AIC_DMA_CFG(DMA_GPAI17),
	AIC_DMA_CFG(DMA_GPAI18),
	AIC_DMA_CFG(DMA_GPAI19),
	AIC_DMA_CFG(DMA_AUDIO_DMIC),
	AIC_DMA_CFG(DMA_AUDIO_ADC),
	AIC_DMA_CFG(DMA_I2S0),
	AIC_DMA_CFG(DMA_I2S1),
	AIC_DMA_CFG(DMA_I2S2),
	AIC_DMA_CFG(DMA_SAI0),
	AIC_DMA_CFG(DMA_SAI1),
	AIC_DMA_CFG(DMA_SAI2),
	AIC_DMA_CFG(DMA_SAI3),
	AIC_DMA_CFG(DMA_CAP0),
	AIC_DMA_CFG(DMA_CAP1),
	AIC_DMA_CFG(DMA_CAP2),
};

const struct aic_dma_inf aic_dma_interface = {
	.nr_chans = NR_CHANS,
	.nr_ports = NR_PORTS,
	.nr_vchans = NR_VCHANS,
	.burst_length = 0x7FFFE,
	.slave_table = aic_dma_slave_table,
};

static const struct of_device_id aic_dma_match[] = {
	{ .compatible = "artinchip,aic-dma-v2.0", .data = &aic_dma_interface },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, aic_dma_match);

static struct platform_driver aic_dma_driver = {
	.probe		= aic_dma_probe,
	.remove		= aic_dma_remove,
	.driver = {
		.name		= "aic-dma",
		.of_match_table	= aic_dma_match,
#ifdef CONFIG_PM
		.pm = &aic_dma_pm_ops,
#endif
	},
};
module_platform_driver(aic_dma_driver);
