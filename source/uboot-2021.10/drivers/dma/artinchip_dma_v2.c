// SPDX-License-Identifier: GPL-2.0+
/*
 * Direct Memory Access ArtInChip driver
 *
 * Copyright (C) 2020-2026 ArtInChip Technology Co.,Ltd.
 */

#include <common.h>
#include <cpu_func.h>
#include <dm.h>
#include <dm/read.h>
#include <dm/device_compat.h>
#include <dma-uclass.h>
#include <memalign.h>
#include <dma.h>
#include <errno.h>
#include <clk.h>
#include <reset.h>
#include <asm/io.h>
#include <linux/iopoll.h>

#define DMA_IRQ_EN_REG(x)	((x) * 0x04 + 0x00)
#define DMA_IRQ_DIS_REG(x)	((x) * 0x04 + 0x20)
#define DMA_IRQ_STA_REG(x)	((x) * 0x04 + 0x40)

#define DMA_CH_CTL1_REG		(0x00)
#define DMA_CH_CTL2_REG		(0x04)
#define DMA_CH_TASK_ADD1_REG	(0x08)
#define DMA_CH_TASK_BCNT_REG	(0x1c)

#define DMA_CH_ENABLE		BIT(0)
#define DMA_CH_ABANDON		BIT(2)

#define DMA_FIFO_SIZE		0x200
#define DMA_LINK_ID_DEF		0xa1c86688
#define DMA_LINK_END_FLAG	0xFFFFFFFC
#define DMA_TASK_CFG2		0xff0000

/* cfg1 bit fields */
#define SRC_PORT_BITSHIFT	0
#define SRC_BURST_BITSHIFT	7
#define SRC_TYPE_BITSHIFT	9
#define SRC_WIDTH_BITSHIFT	12
#define DST_PORT_BITSHIFT	16
#define DST_BURST_BITSHIFT	23
#define DST_TYPE_BITSHIFT	25
#define DST_WIDTH_BITSHIFT	28

#define TYPE_IO_SINGLE		0
#define TYPE_MEMORY		2
#define TYPE_IO_FAST		4

#define DMA_PORT_DRAM		1
#define DMA_PORT_CNT		124
#define DMA_PHY_CH_CNT		4

#define DMA_S_WAIT_D_WAIT	0x5
#define DMA_S_WAIT_D_HANDSHAKE	0x1
#define DMA_S_HANDSHAKE_D_WAIT	0x4

#define DMA_TIMEOUT_US		10000000

/* Default device side {bus width, burst} per port */
struct aic_port_cfg {
	u8 width;
	u8 burst;
};

static const struct aic_port_cfg aic_port_cfg[DMA_PORT_CNT] = {
	[2]	= {4, 1},	/* R_XPWM0 */
	[3]	= {4, 1},	/* R_XPWM1 */
	[4]	= {4, 1},	/* R_XPWM2 */
	[5]	= {4, 1},	/* R_XPWM3 */
	[6]	= {2, 1},	/* R_I2C0 */
	[7]	= {2, 1},	/* R_I2C1 */
	[8]	= {1, 1},	/* R_UART0 */
	[9]	= {1, 1},	/* R_UART1 */
	[10]	= {4, 1},	/* R_CANFD0_00 */
	[11]	= {4, 4},	/* R_CANFD0_01 */
	[12]	= {4, 18},	/* R_CANFD0_02 */
	[13]	= {4, 18},	/* R_CANFD0_03 */
	[14]	= {4, 4},	/* R_CANFD0_04 */
	[15]	= {4, 1},	/* R_CANFD1_00 */
	[16]	= {4, 4},	/* R_CANFD1_01 */
	[17]	= {4, 18},	/* R_CANFD1_02 */
	[18]	= {4, 18},	/* R_CANFD1_03 */
	[19]	= {4, 4},	/* R_CANFD1_04 */
	[20]	= {1, 1},	/* R_SPI */
	[23]	= {4, 1},	/* CANFD0_00 */
	[24]	= {4, 4},	/* CANFD0_01 */
	[25]	= {4, 18},	/* CANFD0_02 */
	[26]	= {4, 18},	/* CANFD0_03 */
	[27]	= {4, 4},	/* CANFD0_04 */
	[28]	= {4, 1},	/* CANFD1_00 */
	[29]	= {4, 4},	/* CANFD1_01 */
	[30]	= {4, 18},	/* CANFD1_02 */
	[31]	= {4, 18},	/* CANFD1_03 */
	[32]	= {4, 4},	/* CANFD1_04 */
	[33]	= {2, 1},	/* I2C0 */
	[34]	= {2, 1},	/* I2C1 */
	[35]	= {2, 1},	/* I2C2 */
	[36]	= {2, 1},	/* I2C3 */
	[37]	= {1, 1},	/* UART0 */
	[38]	= {1, 1},	/* UART1 */
	[39]	= {1, 1},	/* UART2 */
	[40]	= {1, 1},	/* UART3 */
	[41]	= {1, 1},	/* UART4 */
	[42]	= {1, 1},	/* UART5 */
	[43]	= {1, 1},	/* UART6 */
	[44]	= {1, 1},	/* UART7 */
	[45]	= {1, 1},	/* PBUS */
	[49]	= {4, 8},	/* SPI0 */
	[50]	= {4, 8},	/* SPI1 */
	[51]	= {4, 8},	/* SPI2 */
	[52]	= {4, 8},	/* SPI3 */
	[56]	= {4, 1},	/* XPWM0 */
	[57]	= {4, 1},	/* XPWM1 */
	[58]	= {4, 1},	/* XPWM2 */
	[59]	= {4, 1},	/* XPWM3 */
	[60]	= {4, 1},	/* XPWM4 */
	[61]	= {4, 1},	/* XPWM5 */
	[62]	= {4, 1},	/* XPWM6 */
	[63]	= {4, 1},	/* XPWM7 */
	[64]	= {4, 1},	/* EPWM0 */
	[65]	= {4, 1},	/* EPWM1 */
	[66]	= {4, 1},	/* EPWM2 */
	[67]	= {4, 1},	/* EPWM3 */
	[68]	= {4, 1},	/* EPWM4 */
	[69]	= {4, 1},	/* EPWM5 */
	[79]	= {4, 1},	/* RTP */
	[111]	= {2, 1},	/* AUDIO_DMIC */
	[112]	= {2, 1},	/* AUDIO_ADC */
	[113]	= {2, 1},	/* I2S0 */
	[114]	= {2, 1},	/* I2S1 */
	[115]	= {2, 1},	/* I2S2 */
	[116]	= {2, 1},	/* SAI0 */
	[117]	= {2, 1},	/* SAI1 */
	[118]	= {2, 1},	/* SAI2 */
	[119]	= {2, 1},	/* SAI3 */
	[120]	= {2, 1},	/* CAP0 */
	[122]	= {2, 1},	/* CAP1 */
	[123]	= {2, 1},	/* CAP2 */
};

/* DMA task descriptor */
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
};

struct aic_dma_dev {
	struct udevice *dev;
	void __iomem *base;
	struct clk clk;
	struct reset_ctl reset;
	u32 nr_chans;
	u32 ch_inuse;		/* physical channel bitmap */
	u32 bus_width;		/* memory side width, in bytes */
	void *rx_buf[DMA_PHY_CH_CNT];
	u32 rx_len[DMA_PHY_CH_CNT];
};

static inline void *ch_base(struct aic_dma_dev *ud, u32 ch)
{
	return ud->base + 0x100 + ch * 0x80;
}

static u16 convert_burst(u32 maxburst)
{
	if (maxburst <= 1)
		return 0;
	if (maxburst <= 4)
		return 1;
	if (maxburst <= 8)
		return 2;
	return 3;
}

static int aic_dma_phy_request(struct aic_dma_dev *ud)
{
	u32 i;

	for (i = 0; i < ud->nr_chans; i++) {
		if (!(ud->ch_inuse & (1 << i))) {
			ud->ch_inuse |= (1 << i);
			return i;
		}
	}

	return -EBUSY;
}

static void aic_dma_phy_release(struct aic_dma_dev *ud, int id)
{
	ud->ch_inuse &= ~(1 << id);
}

/* Discard the running list, then disable the channel */
static void aic_dma_stop(struct aic_dma_dev *ud, u32 ch)
{
	void *pch = ch_base(ud, ch);

	writel(DMA_CH_ABANDON, pch + DMA_CH_CTL2_REG);
	writel(0x0, pch + DMA_CH_CTL1_REG);
	writel(0x0, pch + DMA_CH_CTL2_REG);
}

static int aic_dma_request(struct dma *dma)
{
	struct aic_dma_dev *ud = dev_get_priv(dma->dev);
	u32 port;
	int phy_ch;

	port = dma->id & 0xFFFF;
	if (port >= DMA_PORT_CNT)
		return -EINVAL;

	phy_ch = aic_dma_phy_request(ud);
	if (phy_ch < 0)
		return phy_ch;

	/* physical channel in the upper 16 bits of the DMA id */
	dma->id |= (u32)phy_ch << 16;
	debug("%s(port %u -> phy ch%u)\n", __func__, port, phy_ch);

	return 0;
}

static int aic_dma_free(struct dma *dma)
{
	struct aic_dma_dev *ud = dev_get_priv(dma->dev);
	u32 port, phy_ch;

	port = dma->id & 0xFFFF;
	phy_ch = dma->id >> 16;
	if (port >= DMA_PORT_CNT || phy_ch >= ud->nr_chans)
		return -EINVAL;

	aic_dma_stop(ud, phy_ch);
	aic_dma_phy_release(ud, phy_ch);

	return 0;
}

static int aic_dma_enable(struct dma *dma)
{
	return 0;
}

static int aic_dma_disable(struct dma *dma)
{
	struct aic_dma_dev *ud = dev_get_priv(dma->dev);
	u32 phy_ch = dma->id >> 16;

	if (phy_ch >= ud->nr_chans)
		return -EINVAL;
	aic_dma_stop(ud, phy_ch);

	return 0;
}

/* Bus width in bytes -> register encoding (log2 of width) */
static u32 aic_dma_log2_width(u32 width_bytes)
{
	switch (width_bytes) {
	case 1:
		return 0;
	case 2:
		return 1;
	case 4:
		return 2;
	case 8:
		return 3;
	case 16:
		return 4;
	default:
		return 0;
	}
}

/* Memory side cfg1, split per side: the opposite side stays zero */
static u32 aic_dma_mem_src_cfg(u32 width_bytes)
{
	u32 width = aic_dma_log2_width(width_bytes);
	u32 cfg = 0;

	cfg |= (DMA_PORT_DRAM << SRC_PORT_BITSHIFT);
	cfg |= (3 << SRC_BURST_BITSHIFT);
	cfg |= (TYPE_MEMORY << SRC_TYPE_BITSHIFT);
	cfg |= (width << SRC_WIDTH_BITSHIFT);

	return cfg;
}

static u32 aic_dma_mem_dst_cfg(u32 width_bytes)
{
	u32 width = aic_dma_log2_width(width_bytes);
	u32 cfg = 0;

	cfg |= (DMA_PORT_DRAM << DST_PORT_BITSHIFT);
	cfg |= (3 << DST_BURST_BITSHIFT);
	cfg |= (TYPE_MEMORY << DST_TYPE_BITSHIFT);
	cfg |= (width << DST_WIDTH_BITSHIFT);

	return cfg;
}

static struct aic_dma_task *aic_dma_alloc_desc(void)
{
	struct aic_dma_task *desc;

	desc = malloc_cache_aligned(sizeof(struct aic_dma_task));
	if (desc)
		memset(desc, 0, sizeof(struct aic_dma_task));

	return desc;
}

/* Start the channel and poll until BCNT reaches len */
static int aic_dma_start_and_wait(struct aic_dma_dev *ud, u32 ch,
				  struct aic_dma_task *desc)
{
	void *pch = ch_base(ud, ch);
	u32 val;
	int ret;

	writel(0x0, pch + DMA_CH_CTL1_REG);

	flush_dcache_range((unsigned long)desc,
			   (unsigned long)desc + sizeof(*desc));

	writel((u32)(unsigned long)desc, pch + DMA_CH_TASK_ADD1_REG);
	writel(0x0, pch + DMA_CH_CTL2_REG);
	writel(DMA_CH_ENABLE, pch + DMA_CH_CTL1_REG);

	ret = readl_poll_timeout(pch + DMA_CH_TASK_BCNT_REG, val,
				 val >= desc->len, DMA_TIMEOUT_US);
	if (ret) {
		dev_err(ud->dev, "ch%u timeout: ctl1 %#x ctl2 %#x bcnt %#x\n",
			ch, readl(pch + DMA_CH_CTL1_REG),
			readl(pch + DMA_CH_CTL2_REG),
			readl(pch + DMA_CH_TASK_BCNT_REG));
		aic_dma_stop(ud, ch);
	}

	return ret;
}

static int aic_dma_send(struct dma *dma, void *src, size_t len,
			void *port_addr)
{
	struct aic_dma_dev *ud = dev_get_priv(dma->dev);
	const struct aic_port_cfg *pc;
	struct aic_dma_task *desc;
	u32 port, phy_ch, ch_cfg;
	u32 start, stop;
	int ret;

	port = dma->id & 0xFFFF;
	phy_ch = dma->id >> 16;
	if (port >= DMA_PORT_CNT || phy_ch >= ud->nr_chans)
		return -EINVAL;
	if (!src || !port_addr || !len)
		return -EINVAL;

	pc = &aic_port_cfg[port];

	desc = aic_dma_alloc_desc();
	if (!desc)
		return -ENOMEM;

	/* MEM -> DEV */
	ch_cfg = aic_dma_mem_src_cfg(ud->bus_width);
	ch_cfg |= (aic_dma_log2_width(pc->width) << DST_WIDTH_BITSHIFT);
	ch_cfg |= (convert_burst(pc->burst) << DST_BURST_BITSHIFT);
	ch_cfg |= (port << DST_PORT_BITSHIFT);
	ch_cfg |= ((pc->burst != 1) ? TYPE_IO_FAST : TYPE_IO_SINGLE) <<
			DST_TYPE_BITSHIFT;

	desc->link_id = DMA_LINK_ID_DEF;
	desc->cfg1 = ch_cfg;
	desc->block_len = pc->width * pc->burst;
	desc->src = (u32)(unsigned long)src;
	desc->dst = (u32)(unsigned long)port_addr;
	desc->len = len;
	desc->cfg2 = DMA_TASK_CFG2;
	desc->p_next = DMA_LINK_END_FLAG;
	desc->mode = DMA_S_WAIT_D_HANDSHAKE;

	start = (unsigned long)src;
	stop = ALIGN(start + len, ARCH_DMA_MINALIGN);
	flush_dcache_range(start, stop);

	ret = aic_dma_start_and_wait(ud, phy_ch, desc);
	free(desc);

	return ret ? -ETIMEDOUT : len;
}

static int aic_dma_prepare_rcv_buf(struct dma *dma, void *dst, size_t size)
{
	struct aic_dma_dev *ud = dev_get_priv(dma->dev);
	u32 phy_ch = dma->id >> 16;

	if (phy_ch >= ud->nr_chans)
		return -EINVAL;

	ud->rx_buf[phy_ch] = dst;
	ud->rx_len[phy_ch] = size;

	return 0;
}

static int aic_dma_receive(struct dma *dma, void **dst, void *port_addr)
{
	struct aic_dma_dev *ud = dev_get_priv(dma->dev);
	const struct aic_port_cfg *pc;
	struct aic_dma_task *desc;
	u32 port, phy_ch, ch_cfg;
	u32 start, stop;
	int ret;

	port = dma->id & 0xFFFF;
	phy_ch = dma->id >> 16;
	if (port >= DMA_PORT_CNT || phy_ch >= ud->nr_chans)
		return -EINVAL;
	if (!dst || !port_addr)
		return -EINVAL;
	if (!ud->rx_len[phy_ch] || !ud->rx_buf[phy_ch])
		return -EINVAL;

	pc = &aic_port_cfg[port];

	desc = aic_dma_alloc_desc();
	if (!desc)
		return -ENOMEM;

	/* DEV -> MEM */
	ch_cfg = aic_dma_mem_dst_cfg(ud->bus_width);
	ch_cfg |= (aic_dma_log2_width(pc->width) << SRC_WIDTH_BITSHIFT);
	ch_cfg |= (convert_burst(pc->burst) << SRC_BURST_BITSHIFT);
	ch_cfg |= (port << SRC_PORT_BITSHIFT);
	ch_cfg |= ((pc->burst != 1) ? TYPE_IO_FAST : TYPE_IO_SINGLE) <<
			SRC_TYPE_BITSHIFT;

	desc->link_id = DMA_LINK_ID_DEF;
	desc->cfg1 = ch_cfg;
	desc->block_len = pc->width * pc->burst;
	desc->src = (u32)(unsigned long)port_addr;
	desc->dst = (u32)(unsigned long)ud->rx_buf[phy_ch];
	desc->len = ud->rx_len[phy_ch];
	desc->cfg2 = DMA_TASK_CFG2;
	desc->p_next = DMA_LINK_END_FLAG;
	desc->mode = DMA_S_HANDSHAKE_D_WAIT;

	start = (unsigned long)ud->rx_buf[phy_ch];
	stop = ALIGN(start + desc->len, ARCH_DMA_MINALIGN);
	invalidate_dcache_range(start, stop);

	ret = aic_dma_start_and_wait(ud, phy_ch, desc);
	if (ret) {
		free(desc);
		return -ETIMEDOUT;
	}

	invalidate_dcache_range(start, stop);

	*dst = ud->rx_buf[phy_ch];
	ret = ud->rx_len[phy_ch];
	ud->rx_buf[phy_ch] = NULL;
	ud->rx_len[phy_ch] = 0;
	free(desc);

	return ret;
}

static int aic_dma_transfer(struct udevice *dev, int direction,
			    void *dst, void *src, size_t len)
{
	struct aic_dma_dev *ud = dev_get_priv(dev);
	struct aic_dma_task *desc;
	u32 start, stop;
	int ret, phy_ch;

	if (direction != DMA_MEM_TO_MEM)
		return -EINVAL;
	if (!dst || !src || !len)
		return -EINVAL;

	phy_ch = aic_dma_phy_request(ud);
	if (phy_ch < 0)
		return phy_ch;

	desc = aic_dma_alloc_desc();
	if (!desc) {
		aic_dma_phy_release(ud, phy_ch);
		return -ENOMEM;
	}

	/* MEM -> MEM */
	desc->link_id = DMA_LINK_ID_DEF;
	desc->cfg1 = aic_dma_mem_src_cfg(ud->bus_width) |
		     aic_dma_mem_dst_cfg(ud->bus_width);
	desc->block_len = DMA_FIFO_SIZE / 2;
	desc->src = (u32)(unsigned long)src;
	desc->dst = (u32)(unsigned long)dst;
	desc->len = len;
	desc->cfg2 = DMA_TASK_CFG2;
	desc->p_next = DMA_LINK_END_FLAG;
	desc->mode = DMA_S_WAIT_D_WAIT;

	start = (unsigned long)src;
	stop = ALIGN(start + len, ARCH_DMA_MINALIGN);
	flush_dcache_range(start, stop);

	start = (unsigned long)dst;
	stop = ALIGN(start + len, ARCH_DMA_MINALIGN);
	invalidate_dcache_range(start, stop);

	ret = aic_dma_start_and_wait(ud, phy_ch, desc);

	if (ret) {
		aic_dma_stop(ud, phy_ch);
		ret = -EFAULT;
	} else {
		invalidate_dcache_range(start, stop);
	}

	aic_dma_phy_release(ud, phy_ch);
	free(desc);

	return ret ? ret : len;
}

static const struct dma_ops aic_dma_ops = {
	.request	 = aic_dma_request,
	.rfree		 = aic_dma_free,
	.enable		 = aic_dma_enable,
	.disable	 = aic_dma_disable,
	.send		 = aic_dma_send,
	.receive	 = aic_dma_receive,
	.prepare_rcv_buf = aic_dma_prepare_rcv_buf,
	.transfer	 = aic_dma_transfer,
};

static int aic_dma_probe(struct udevice *dev)
{
	struct dma_dev_priv *uc_priv = dev_get_uclass_priv(dev);
	struct aic_dma_dev *ud = dev_get_priv(dev);
	u32 val;
	int i, ret = 0;

	uc_priv->supported = DMA_SUPPORTS_MEM_TO_MEM |
			     DMA_SUPPORTS_MEM_TO_DEV |
			     DMA_SUPPORTS_DEV_TO_MEM;

	ud->dev = dev;
	ud->base = dev_read_addr_ptr(dev);
	ud->nr_chans = DMA_PHY_CH_CNT;
	ud->bus_width = 16;

	if (!dev_read_u32(dev, "aic,dma_chan_num", &val) && val != 0)
		ud->nr_chans = min(val, (u32)DMA_PHY_CH_CNT);
	if (!dev_read_u32(dev, "aic,dma_bus_width", &val))
		ud->bus_width = val;

#if !defined(CONFIG_SPL_BUILD) || defined(CONFIG_SPL_CLK_ARTINCHIP)
	ret = clk_get_by_index(dev, 0, &ud->clk);
	if (ret < 0) {
		dev_err(dev, "failed to get clock\n");
		return ret;
	}
	ret = clk_enable(&ud->clk);
	if (ret < 0) {
		pr_err("error enabling clock\n");
		return ret;
	}
	ret = reset_get_by_index(dev, 0, &ud->reset);
	if (ret == 0) {
		ret = reset_deassert(&ud->reset);
		if (ret < 0) {
			pr_err("error deasserting reset\n");
			return ret;
		}
	} else if (ret != -ENOENT) {
		dev_err(dev, "failed to get reset\n");
		return ret;
	}
#endif

	/* disable irqs, clear pending status, abort leftovers */
	for (i = 0; i <= (ud->nr_chans - 1) / 4; i++) {
		writel(0x1, ud->base + DMA_IRQ_DIS_REG(i));
		val = readl(ud->base + DMA_IRQ_STA_REG(i));
		writel(val, ud->base + DMA_IRQ_STA_REG(i));
	}
	for (i = 0; i < ud->nr_chans; i++)
		aic_dma_stop(ud, i);

	dev_dbg(dev, "%s done.\n", __func__);
	return ret;
}

static const struct udevice_id aic_dma_ids[] = {
	{ .compatible = "artinchip,aic-dma-v2.0" },
	{ }
};

U_BOOT_DRIVER(aic_dma_v2) = {
	.name      = "artinchip_aic_dma_v2",
	.id        = UCLASS_DMA,
	.of_match  = aic_dma_ids,
	.ops       = &aic_dma_ops,
	.probe     = aic_dma_probe,
	.priv_auto = sizeof(struct aic_dma_dev),
};
