// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * GPAI driver of ArtInChip SoC
 *
 * Copyright (C) 2020-2026 ArtInChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 *           Siyao Li <siyao.li@artinchip.com>
 */

#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/clk.h>
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/reset.h>
#include <linux/iio/iio.h>
#include <linux/iio/events.h>
#include <linux/dmaengine.h>
#include <linux/iio/buffer.h>
#include <linux/iio/buffer-dmaengine.h>
#include <linux/dma-mapping.h>
#include <linux/iio/trigger.h>
#include <linux/iio/trigger_consumer.h>
#include <linux/iio/triggered_buffer.h>

#define AIC_GPAI_NAME			"aic-gpai"
#if defined(CONFIG_ARTINCHIP_GPAI_V20)
#define AIC_GPAI_CH_NUM			10
#define AIC_GPAI_BIT_WIDTH		12
#endif
#if defined(CONFIG_ARTINCHIP_GPAI_V21)
#define AIC_GPAI_CH_NUM			24
#define AIC_GPAI_BIT_WIDTH		14
#endif
#if defined(CONFIG_ARTINCHIP_GPAI_V22)
#define AIC_GPAI_CH_NUM			16
#define AIC_GPAI_BIT_WIDTH		12
#endif
#define AIC_GPAI_TIMEOUT		msecs_to_jiffies(1000)
#define GPAI_FIFO_MAX_DEPTH		32

enum aic_gpai_mode {
	AIC_GPAI_MODE_SINGLE = 0,
	AIC_GPAI_MODE_PERIOD = 1
};

#if defined(CONFIG_ARTINCHIP_GPAI_V20)
enum aic_gpai_obtain_data_mode {
	AIC_GPAI_OBTAIN_DATA_BY_CPU = 0,
	AIC_GPAI_OBTAIN_DATA_BY_DMA = 1,
	AIC_GPAI_OBTAIN_DATA_BY_DO = 2
};
#endif
#if defined(CONFIG_ARTINCHIP_GPAI_V21) || defined(CONFIG_ARTINCHIP_GPAI_V22)
enum aic_gpai_obtain_data_mode {
	AIC_GPAI_OBTAIN_DATA_BY_CPU = 0,
	AIC_GPAI_OBTAIN_DATA_BY_DMA = 1
};
#endif

/* Register definition of GPAI Controller */
#define GPAI_MCHS			0x000
#define GPAI_MCHC			0x004
#define GPAI_INTS			0x008
#define GPAI_INTC			0x00C
#define GPAI_INTSAT			0x010
#define GPAI_DRQS			0x014
#define GPAI_DRQC			0x018

#if defined(CONFIG_ARTINCHIP_GPAI_V20)
#define GPAI_CHn_MASK			0x1f
#else
#define GPAI_CHn_MASK			0x3f
#endif
#define GPAI_CHnCR(n)			(0x100 + (((n) & GPAI_CHn_MASK) << 6) + 0x00)
#define GPAI_CHnINT(n)			(0x100 + (((n) & GPAI_CHn_MASK) << 6) + 0x04)
#define GPAI_CHnPSI(n)			(0x100 + (((n) & GPAI_CHn_MASK) << 6) + 0x08)
#define GPAI_CHnHLAT(n)			(0x100 + (((n) & GPAI_CHn_MASK) << 6) + 0x10)
#define GPAI_CHnLLAT(n)			(0x100 + (((n) & GPAI_CHn_MASK) << 6) + 0x14)
#define GPAI_CHnACR(n)			(0x100 + (((n) & GPAI_CHn_MASK) << 6) + 0x18)
#define GPAI_CHnFCR(n)			(0x100 + (((n) & GPAI_CHn_MASK) << 6) + 0x20)
#define GPAI_CHnDATA(n)			(0x100 + (((n) & GPAI_CHn_MASK) << 6) + 0x24)
#define GPAI_VERSION			0xFFC

#define GPAI_MCHS_CHCNT_MASK		GENMASK(7, 2)
#define GPAI_MCHS_CH0_SET		BIT(8)
#define GPAI_MCHS_CH_SET(n)		(GPAI_MCHS_CH0_SET << (n))
#define GPAI_MCHS_MDSET			BIT(0)
#define GPAI_MCHC_CH0_CLS		BIT(8)
#define GPAI_MCHC_CH_CLS(n)		(GPAI_MCHC_CH0_CLS << (n))
#define GPAI_MCHC_MDCLS			BIT(0)
#if defined(CONFIG_ARTINCHIP_GPAI_V21) || defined(CONFIG_ARTINCHIP_GPAI_V22)
#define GPAI_MCHS_ADC_SEL_SET		BIT(1)
#define GPAI_MCHC_ADC_SEL_CLS		BIT(1)
#else
#define GPAI_MCHS_ADC_SEL_SET		0
#define GPAI_MCHC_ADC_SEL_CLS		0
#endif

#define GPAI_INTS_CH0_INT_SET		BIT(0)
#define GPAI_INTS_CH_INT_SET(n)		(GPAI_INTS_CH0_INT_SET << (n))
#define GPAI_INTC_CH0_INT_CLS		BIT(0)
#define GPAI_INTC_CH_INT_CLS(n)		(GPAI_INTC_CH0_INT_CLS << (n))
#define GPAI_INTSAT_CH0_INT_FLG		BIT(0)
#define GPAI_INTSAT_CH_INT_FLG(n)	(GPAI_INTSAT_CH0_INT_FLG << (n))

#if defined(CONFIG_ARTINCHIP_GPAI_V20)
#define GPAI_DRQS_CH0_DRQ_SAT		BIT(16)
#define GPAI_DRQS_CH_DRQ_SAT(n)		(GPAI_DRQS_CH0_DRQ_SAT << (n))
#endif
#define GPAI_DRQS_CH0_DRQ_SET		BIT(0)
#define GPAI_DRQS_CH_DRQ_SET(n)		(GPAI_DRQS_CH0_DRQ_SET << (n))
#define GPAI_DRQC_CH0_DRQ_CLS		BIT(0)
#define GPAI_DRQC_CH_DRQ_CLS(n)		(GPAI_DRQC_CH0_DRQ_CLS << (n))

#define GPAI_CHnCR_SBC_SHIFT		24
#define GPAI_CHnCR_SBC_2_POINTS		1
#define GPAI_CHnCR_SBC_4_POINTS		2
#define GPAI_CHnCR_SBC_8_POINTS		3

#define GPAI_CHnCR_SBC_SHIFT		24
#define GPAI_CHnCR_SBC_MASK		GENMASK(25, 24)
#define GPAI_CHnCR_HIGH_ADC_PRIORITY	BIT(4)
#define GPAI_CHnCR_PERIOD_SAMPLE_EN	BIT(1)
#define GPAI_CHnCR_SINGLE_SAMPLE_EN	BIT(0)

#define GPAI_CHnINT_LLA_RM_FLAG		BIT(23)
#define GPAI_CHnINT_LLA_VALID_FLAG	BIT(22)
#define GPAI_CHnINT_HLA_RM_FLAG		BIT(21)
#define GPAI_CHnINT_HLA_VALID_FLAG	BIT(20)
#define GPAI_CHnINT_FIFO_ERR_FLAG	BIT(17)
#define GPAI_CHnINT_DRDY_FLG		BIT(16)
#define GPAI_CHnINT_LLA_RM_IE		BIT(7)
#define GPAI_CHnINT_LLA_VALID_IE	BIT(6)
#define GPAI_CHnINT_HLA_RM_IE		BIT(5)
#define GPAI_CHnINT_HLA_VALID_IE	BIT(4)
#define GPAI_CHnINT_FIFO_ERR_IE		BIT(1)
#define GPAI_CHnINT_DAT_RDY_IE		BIT(0)

#define GPAI_THD_RANGE			30
#define GPAI_CHnLAT_HLLA_RM_THD_SHIFT	16
#define GPAI_CHnLAT_HLLA_RM_THD_MASK	GENMASK(29, 16)
#define GPAI_CHnLAT_HLLA_THD_MASK	GENMASK(13, 0)
#define GPAI_CHnLAT_HLA_RM_THD(n)	((n) - GPAI_THD_RANGE)
#define GPAI_CHnLAT_LLA_RM_THD(n)	((n) + GPAI_THD_RANGE)

#define GPAI_CHnACR_FIFO_DEPTH		GENMASK(23, 16)
#define GPAI_CHnACR_DISCARD_NOR_DAT	BIT(6)
#define GPAI_CHnACR_DISCARD_LL_DAT	BIT(5)
#define GPAI_CHnACR_DISCARD_HL_DAT	BIT(4)
#define GPAI_CHnACR_LLA_EN		BIT(1)
#define GPAI_CHnACR_HLA_EN		BIT(0)

#define GPAI_CHnFCR_DAT_CNT_MAX(ch)	((ch) > 1 ? 0x8 : 0x40)
#define GPAI_CHnFCR_DAT_CNT_SHIFT	24
#define GPAI_CHnFCR_DAT_CNT_MASK	GENMASK(30, 24)
#define GPAI_CHnFCR_UF_STS		BIT(18)
#define GPAI_CHnFCR_OF_STS		BIT(17)
#define GPAI_CHnFCR_DAT_RDY_THD_SHIFT	8
#define GPAI_CHnFCR_DAT_RDY_THD_MASK	GENMASK(15, 8)
#define GPAI_CHnFCR_FLUSH		BIT(0)
#define GPAI_ADC_DATA_MIN		0x0
#define GPAI_ADC_DATA_STEP		0x1

#define GPAI_SRC_RX_MAXBURST		1
#define GPAI_DST_RX_MAXBURST		16

#define GPAI_DMA_BUFFER_SIZE		256

#define GPAI_INVALID_DATA_12BIT		0xFFF
#define GPAI_INVALID_DATA_14BIT		0x3FFF

// ADC sampling accuracy type
enum aic_adc_bit_width {
	AIC_GPAI_ADC_12BIT = 0,
	AIC_GPAI_ADC_14BIT = 1
};

struct aic_gpai_buf_info
{
	void *buf;
	uint32_t buf_len;
};

struct aic_gpai_transfer_info
{
	dma_addr_t addr;
	u32 maxburst;
	unsigned int slave_id;
	void *filter_data;
	const char *chan_name;
	unsigned int fifo_size;
	unsigned int flags;
	struct dma_chan *dma_rx;
	struct aic_gpai_buf_info buf_info;
};

struct aic_gpai_ch {
	u32 id;
	u32 smp_period;
	u16 fifo_data[GPAI_FIFO_MAX_DEPTH];
	u16 latest_data;
	u16 fifo_thd;
	u16 hla_thd;
	u16 hla_rm_thd;
	u16 lla_thd;
	u16 lla_rm_thd;
	bool available;
	bool hla_enable; // high-level alarm
	bool lla_enable; // low-level alarm
	u8 fifo_valid_cnt;
	u8 dma_port_id;
	enum aic_gpai_mode mode;
	enum aic_gpai_obtain_data_mode obtain_data_mode;
	struct aic_gpai_transfer_info rx_info;

	struct completion complete;
};

struct aic_gpai_data {
	int				bit_width;
	const struct iio_chan_spec	*channels;
	int				num_channels;
	u32				fifo_depth[AIC_GPAI_CH_NUM];
};

struct aic_gpai_dev {
	struct platform_device		*pdev;
	void __iomem			*regs;
	struct clk			*clk;
	struct reset_control		*rst;
	u32				irq;
	u32				pclk_rate;
	struct resource			*mem_res;
	struct dma_slave_config		config;

	struct aic_gpai_ch		chan[AIC_GPAI_CH_NUM];
	bool				support_14bit;
	enum aic_adc_bit_width		bit_width;
	const struct aic_gpai_data	*data;
	char chan_name[AIC_GPAI_CH_NUM][10];
	const char *dma_name[AIC_GPAI_CH_NUM];

	u8 *rx_buf;
	unsigned int bufi; /* Buffer current position */
	unsigned int buf_sz; /* Buffer size */
	struct dma_chan	*dma_chan[AIC_GPAI_CH_NUM];
	dma_addr_t dma_buf;
	unsigned int dma_triggered_chan;
	const struct aic_gpai_ops *ops;
};

struct aic_gpai_ops {
	void (*gpai_adc_sel_enable)(void __iomem *regs);
	u16 (*gpai_chndata_read)(struct aic_gpai_dev *gpai, int ch);
	const int *gpai_raw_available;
};

static DEFINE_SPINLOCK(user_lock);

// TODO: Add the transform algorithm, offered by SD later
static s32 gpai_data2vol(u16 data)
{
	return data;
}

static u16 gpai_vol2data(s32 vol)
{
	return vol;
}

static u32 gpai_ms2itv(struct aic_gpai_dev *gpai, u32 ms)
{
	u32 tmp = 0;

	if (of_device_is_compatible(gpai->pdev->dev.of_node,
				    "artinchip,aic-gpai-v0.1")) {
		dev_info(&gpai->pdev->dev, "Use a max period");
		/* Only the low 16bit is valid, so set a max number */
		return 0xFFFF;
	}

	tmp = gpai->pclk_rate / 1000;
	tmp *= ms;
	return tmp;
}

static void gpai_reg_enable(void __iomem *base, int offset, int bit)
{
	int tmp = readl(base + offset);

	tmp |= bit;
	writel(tmp, base + offset);
}

static void gpai_enable(void __iomem *regs, int enable)
{
	unsigned long flags;

	spin_lock_irqsave(&user_lock, flags);
	if (enable)
		gpai_reg_enable(regs, GPAI_MCHS, GPAI_MCHS_MDSET);
	else
		gpai_reg_enable(regs, GPAI_MCHC, GPAI_MCHC_MDCLS);
	spin_unlock_irqrestore(&user_lock, flags);
}

static void gpai_ch_enable(void __iomem *regs, u32 ch, int enable)
{
	unsigned long flags;

	spin_lock_irqsave(&user_lock, flags);
	if (enable)
		gpai_reg_enable(regs, GPAI_MCHS, GPAI_MCHS_CH_SET(ch));
	else
		gpai_reg_enable(regs, GPAI_MCHC, GPAI_MCHC_CH_CLS(ch));
	spin_unlock_irqrestore(&user_lock, flags);
}

static void gpai_int_enable(void __iomem *regs, u32 ch, u32 enable, u32 detail)
{
	if (enable) {
		gpai_reg_enable(regs, GPAI_INTS, GPAI_INTS_CH_INT_SET(ch));
		writel(detail, regs + GPAI_CHnINT(ch));
	} else {
		gpai_reg_enable(regs, GPAI_INTC, GPAI_INTC_CH_INT_CLS(ch));
		writel(0, regs + GPAI_CHnINT(ch));
	}
}

static void gpai_drq_enable(void __iomem *regs, u32 ch, u32 enable)
{
	if (enable)
		gpai_reg_enable(regs, GPAI_DRQS, GPAI_DRQS_CH_DRQ_SET(ch));
	else
		gpai_reg_enable(regs, GPAI_DRQC, GPAI_DRQC_CH_DRQ_CLS(ch));
}

static void gpai_adc_sel_enable_12bit(void __iomem *regs)
{
	unsigned long flags;

	//Select the 12 bit ADC
	spin_lock_irqsave(&user_lock, flags);
	gpai_reg_enable(regs, GPAI_MCHS, GPAI_MCHS_ADC_SEL_SET);
	spin_unlock_irqrestore(&user_lock, flags);
}

static void gpai_adc_sel_enable_14bit(void __iomem *regs)
{
	unsigned long flags;

	//Select the 14 bit ADC
	spin_lock_irqsave(&user_lock, flags);
	gpai_reg_enable(regs, GPAI_MCHC, GPAI_MCHC_ADC_SEL_CLS);
	spin_unlock_irqrestore(&user_lock, flags);
}

static void gpai_fifo_init(struct aic_gpai_dev *gpai, u32 ch)
{
	u32 val = 0;

	val = 1 << GPAI_CHnFCR_DAT_RDY_THD_SHIFT;
	writel(val, gpai->regs + GPAI_CHnFCR(ch));
}

static void gpai_fifo_flush(struct aic_gpai_dev *gpai, u32 ch)
{
	struct device *dev = &gpai->pdev->dev;
	void __iomem *regs = gpai->regs;
	u32 val = readl(regs + GPAI_CHnFCR(ch));

	if (val & GPAI_CHnFCR_UF_STS)
		dev_err(dev, "ch%d FIFO is Underflow!%#x\n", ch, val);
	if (val & GPAI_CHnFCR_OF_STS)
		dev_err(dev, "ch%d FIFO is Overflow!%#x\n", ch, val);

	writel(val | GPAI_CHnFCR_FLUSH, regs + GPAI_CHnFCR(ch));
}

static void gpai_single_mode(void __iomem *regs, u32 ch)
{
	u32 val = 0;
	unsigned long flags;

	spin_lock_irqsave(&user_lock, flags);

	val = readl(regs + GPAI_CHnCR(ch));
	val |= GPAI_CHnCR_SBC_8_POINTS << GPAI_CHnCR_SBC_SHIFT
		| GPAI_CHnCR_SINGLE_SAMPLE_EN;
	writel(val, regs + GPAI_CHnCR(ch));

	gpai_int_enable(regs, ch, 1,
			GPAI_CHnINT_DAT_RDY_IE | GPAI_CHnINT_FIFO_ERR_IE);
	spin_unlock_irqrestore(&user_lock, flags);
}

/* Only in period mode, HLA and LLA are available */
static void gpai_period_mode(struct aic_gpai_dev *gpai, u32 ch)
{
	u32 val, acr = 0;
	u32 detail = GPAI_CHnINT_DAT_RDY_IE | GPAI_CHnINT_FIFO_ERR_IE;
	void __iomem *regs = gpai->regs;
	struct aic_gpai_ch *chan = &gpai->chan[ch];
	unsigned long flags;

	spin_lock_irqsave(&user_lock, flags);
	if (chan->hla_enable) {
		detail |= GPAI_CHnINT_HLA_RM_IE | GPAI_CHnINT_HLA_VALID_IE;
		val = ((chan->hla_rm_thd << GPAI_CHnLAT_HLLA_RM_THD_SHIFT)
			& GPAI_CHnLAT_HLLA_RM_THD_MASK)
			| (chan->hla_thd & GPAI_CHnLAT_HLLA_THD_MASK);
		writel(val, regs + GPAI_CHnHLAT(ch));
		acr |= GPAI_CHnACR_HLA_EN;
	}

	if (chan->lla_enable) {
		detail |= GPAI_CHnINT_LLA_VALID_IE | GPAI_CHnINT_LLA_RM_IE;
		val = ((chan->lla_rm_thd << GPAI_CHnLAT_HLLA_RM_THD_SHIFT)
			& GPAI_CHnLAT_HLLA_RM_THD_MASK)
			| (chan->lla_thd & GPAI_CHnLAT_HLLA_THD_MASK);
		writel(val, regs + GPAI_CHnLLAT(ch));
		acr |= GPAI_CHnACR_LLA_EN;
	}

	if (chan->obtain_data_mode == AIC_GPAI_OBTAIN_DATA_BY_CPU)
		gpai_int_enable(regs, ch, 1, detail);

	writel(acr, regs + GPAI_CHnACR(ch));
	writel(chan->smp_period, regs + GPAI_CHnPSI(ch));

	val = readl(regs + GPAI_CHnCR(ch));
	val |= GPAI_CHnCR_SBC_8_POINTS << GPAI_CHnCR_SBC_SHIFT
		| GPAI_CHnCR_PERIOD_SAMPLE_EN;
	writel(val, regs + GPAI_CHnCR(ch));

	spin_unlock_irqrestore(&user_lock, flags);
}

static void gpai_check_thd(struct aic_gpai_dev *gpai, u32 ch)
{
	struct aic_gpai_ch *chan = &gpai->chan[ch];
	s32 hla, lla;

	hla = gpai_data2vol(chan->hla_thd);
	if (hla > gpai->ops->gpai_raw_available[2]) {
		dev_warn(&gpai->pdev->dev, "HLA thd out of range: ch%d %d\n", ch, hla);
		hla = gpai->ops->gpai_raw_available[2];
		chan->hla_thd = gpai_vol2data(hla);
		chan->hla_rm_thd =
			gpai_vol2data(GPAI_CHnLAT_HLA_RM_THD(hla));
	}

	lla = gpai_data2vol(chan->lla_rm_thd);
	if (lla > gpai->ops->gpai_raw_available[2]) {
		dev_warn(&gpai->pdev->dev, "LLA thd out of range: ch%d\n", ch);
		lla = gpai->ops->gpai_raw_available[2];
		chan->lla_rm_thd = gpai_vol2data(lla);
		chan->lla_thd = gpai_vol2data(lla - GPAI_THD_RANGE);
	}

	if (gpai->bit_width == AIC_GPAI_ADC_12BIT && gpai->support_14bit) {
		chan->hla_thd <<= 2;
		chan->hla_rm_thd <<= 2;
		chan->lla_thd <<= 2;
		chan->lla_rm_thd <<= 2;
	}
}

static int gpai_ch_init(struct aic_gpai_dev *gpai, u32 ch)
{
	struct aic_gpai_ch *chan = &gpai->chan[ch];

	gpai_check_thd(gpai, ch);
	init_completion(&chan->complete);
	gpai_ch_enable(gpai->regs, ch, 1);
	gpai_fifo_init(gpai, ch);
	if (chan->mode == AIC_GPAI_MODE_PERIOD)
		gpai_period_mode(gpai, ch);

	/* For single mode, should init the channel in .read_raw() */
	return 0;
}

static u16 gpai_chndata_read_12bit(struct aic_gpai_dev *gpai, int ch)
{
	if (gpai->support_14bit)
		return readl(gpai->regs + GPAI_CHnDATA(ch)) >> 2;
	else
		return readl(gpai->regs + GPAI_CHnDATA(ch));
}

static u16 gpai_chndata_read_14bit(struct aic_gpai_dev *gpai, int ch)
{
	return readl(gpai->regs + GPAI_CHnDATA(ch));
}

static ssize_t status_show(struct device *dev,
			   struct device_attribute *devattr, char *buf)
{
	struct iio_dev *iodev = dev_get_drvdata(dev);
	struct aic_gpai_dev *gpai = iio_priv(iodev);
	int version, mcr, intr, dma, hlat, llat;
	struct aic_gpai_ch *chan = NULL;
	int n = 0;
	int i;

	version = readl(gpai->regs + GPAI_VERSION);
	mcr = readl(gpai->regs + GPAI_MCHS);
	intr = readl(gpai->regs + GPAI_INTS);
	dma = readl(gpai->regs + GPAI_DRQS);

	n += sprintf(buf + n, "GPAI Module V%d.%d%d:\n",
		     version >> 8, (version >> 4) & 0xF, version & 0xF);
	n += sprintf(buf + n, "Channel Number: %ld\n",
		     (mcr & GPAI_MCHS_CHCNT_MASK) >> 2);
	n += sprintf(buf + n, "%-5s %-5s %-5s %-5s %-5s %-5s %-5s %-5s %-5s\n",
		     "CH", "MODE", "EN", "INT", "DMA", "LLA", "LRM", "HRM", "HLA");

	for (i = 0; i < AIC_GPAI_CH_NUM; i++) {
		chan = &gpai->chan[i];
		if (!chan->available)
			continue;

		hlat = readl(gpai->regs + GPAI_CHnHLAT(i));
		llat = readl(gpai->regs + GPAI_CHnLLAT(i));

		n += sprintf(buf + n, "%-5d %-5s %-5d %-5d %-5d %-5ld %-5ld %-5ld %-5ld\n",
			     i, (chan->mode == AIC_GPAI_MODE_PERIOD) ? "P" : "S",
			     !!(mcr & GPAI_MCHS_CH_SET(i)),
			     !!(intr & GPAI_INTS_CH_INT_SET(i)),
			     !!(dma & GPAI_DRQS_CH_DRQ_SET(i)),
			     (llat & GPAI_CHnLAT_HLLA_THD_MASK),
			     (llat & GPAI_CHnLAT_HLLA_RM_THD_MASK) >>
			     GPAI_CHnLAT_HLLA_RM_THD_SHIFT,
			     (hlat & GPAI_CHnLAT_HLLA_RM_THD_MASK) >>
			     GPAI_CHnLAT_HLLA_RM_THD_SHIFT,
			     (hlat & GPAI_CHnLAT_HLLA_THD_MASK));
	}

	return n;
}
static DEVICE_ATTR_RO(status);

static const struct attribute *aic_gpai_attr[] = {
	&dev_attr_status.attr,
	NULL
};

static int aic_gpai_read_dat(struct aic_gpai_dev *gpai, u32 ch)
{
	u32 i;
	void __iomem *regs = gpai->regs;
	struct device *dev = &gpai->pdev->dev;
	struct aic_gpai_ch *chan = &gpai->chan[ch];
	u32 temp = 0;

	u32 cnt = (readl(regs + GPAI_CHnFCR(ch)) & GPAI_CHnFCR_DAT_CNT_MASK)
			>> GPAI_CHnFCR_DAT_CNT_SHIFT;
	if (unlikely(cnt == 0 || cnt > min(GPAI_CHnFCR_DAT_CNT_MAX(ch), GPAI_FIFO_MAX_DEPTH))) {
		dev_err(dev, "ch%d invalid data count %d\n", ch, cnt);
		return -1;
	}

	chan->latest_data = 0;

	/* Record the average data as to now */
	for (i = 0; i < cnt; i++) {
		chan->fifo_data[i] = gpai->ops->gpai_chndata_read(gpai, ch);
		temp += chan->fifo_data[i];
		dev_dbg(dev, "ch%d data: [%d] %d\n", ch, i, chan->fifo_data[i]);
	}
	chan->fifo_valid_cnt = cnt;
	chan->latest_data = temp / cnt;
	dev_dbg(dev, "There are %d data ready in ch%d, last %d\n", cnt,
		ch, chan->latest_data);

	return 0;
}

static int aic_gpai_read_raw(struct iio_dev *iodev,
				struct iio_chan_spec const *chan,
				int *val, int *val2, long mask)
{
	struct aic_gpai_dev *gpai = iio_priv(iodev);
	struct device *dev = &gpai->pdev->dev;
	struct aic_gpai_ch *gpai_ch = NULL;
	u32 ch = chan->channel;
	unsigned long flags;

	if (unlikely(chan->channel < 0 || chan->channel >= AIC_GPAI_CH_NUM)) {
		dev_err(dev, "Invalid channel No.%d", chan->channel);
		return -ENODEV;
	}
	gpai_ch = &gpai->chan[ch];
	if (!gpai_ch->available) {
		dev_dbg(dev, "Channel %d is unavailable", ch);
		return -ENODEV;
	}

	dev_dbg(&gpai->pdev->dev, "ch %d, mask %#lx\n", ch, mask);
	switch (mask) {
	case IIO_CHAN_INFO_RAW:
		spin_lock_irqsave(&user_lock, flags);
		reinit_completion(&gpai_ch->complete);
		spin_unlock_irqrestore(&user_lock, flags);

		if (gpai_ch->mode == AIC_GPAI_MODE_SINGLE) {
			gpai_ch_enable(gpai->regs, ch, 1);
			gpai_single_mode(gpai->regs, ch);
		}
		if (!wait_for_completion_timeout(&gpai_ch->complete,
						 AIC_GPAI_TIMEOUT)) {
			dev_err(dev, "Ch%d read timeout!\n", ch);
			gpai_ch_enable(gpai->regs, ch, 0);
			return -ETIMEDOUT;
		}
		if (gpai_ch->mode == AIC_GPAI_MODE_SINGLE)
			gpai_ch_enable(gpai->regs, ch, 0);

		*val = gpai_data2vol(gpai_ch->latest_data);
		return IIO_VAL_INT;

	case IIO_CHAN_INFO_SCALE:
	default:
		return -EINVAL;
	}
	return 0;
}

static const struct iio_event_spec aic_gpai_event[] = {
	{	.type = IIO_EV_TYPE_THRESH,
		.dir = IIO_EV_DIR_RISING,
		.mask_separate = BIT(IIO_EV_INFO_VALUE) |
				BIT(IIO_EV_INFO_ENABLE),
	},
	{
		.type = IIO_EV_TYPE_THRESH,
		.dir = IIO_EV_DIR_FALLING,
		.mask_separate = BIT(IIO_EV_INFO_VALUE) |
				BIT(IIO_EV_INFO_ENABLE),
	}
};

static irqreturn_t aic_gpai_isr(int irq, void *dev_id)
{
	struct aic_gpai_dev *gpai = dev_id;
	struct device *dev = &gpai->pdev->dev;
	struct iio_dev *iodev = dev_get_drvdata(dev);
	void __iomem *regs = gpai->regs;
	struct aic_gpai_ch *chan = NULL;
	u32 ch_flag = 0, ch_int = 0;
	int i, ret = 0;

	spin_lock(&user_lock);

	ch_flag = readl(regs + GPAI_INTSAT);

	for (i = 0; i < AIC_GPAI_CH_NUM; i++) {
		if (!(ch_flag & GPAI_INTSAT_CH_INT_FLG(i)))
			continue;

		ret = 0;
		chan = &gpai->chan[i];
		ch_int = readl(regs + GPAI_CHnINT(i));
		if (ch_int & GPAI_CHnINT_DRDY_FLG) {
			ret = aic_gpai_read_dat(gpai, i);
			complete(&chan->complete);

			if (gpai->bit_width == AIC_GPAI_ADC_14BIT) {
				if (chan->latest_data == GPAI_INVALID_DATA_14BIT)
					ret = -1;
			} else {
				if (chan->latest_data == GPAI_INVALID_DATA_12BIT)
					ret = -1;
			}
		}
		writel(ch_int, regs + GPAI_CHnINT(i));
		if (ret)
			continue;

		if (ch_int & GPAI_CHnINT_LLA_VALID_FLAG) {
			iio_push_event(iodev,
				       IIO_UNMOD_EVENT_CODE(IIO_ANGL, i,
							    IIO_EV_TYPE_THRESH,
							    IIO_EV_DIR_FALLING),
				       iio_get_time_ns(iodev));
			dev_warn(dev, "LLA: ch%d %d!\n", i, chan->latest_data);
		}
		if (ch_int & GPAI_CHnINT_LLA_RM_FLAG) {
			dev_warn(dev, "LLA removed: ch%d %d\n", i,
				 chan->latest_data);
		}

		if (ch_int & GPAI_CHnINT_HLA_VALID_FLAG) {
			iio_push_event(iodev,
				       IIO_UNMOD_EVENT_CODE(IIO_ANGL, i,
							    IIO_EV_TYPE_THRESH,
							    IIO_EV_DIR_RISING),
				       iio_get_time_ns(iodev));
			dev_warn(dev, "HLA: ch%d %d!\n", i, chan->latest_data);
		}

		if (ch_int & GPAI_CHnINT_HLA_RM_FLAG) {
			dev_warn(dev, "HLA removed: ch%d %d\n", i,
				 chan->latest_data);
		}
		if (ch_int & GPAI_CHnINT_FIFO_ERR_FLAG)
			gpai_fifo_flush(gpai, i);
	}
	spin_unlock(&user_lock);
	dev_dbg(dev, "IRQ flag %#x, detail %#x\n", ch_flag, ch_int);

	return IRQ_HANDLED;
}

static struct iio_chan_spec gpai_channel(int index, const char *id, int bits)
{
	struct iio_chan_spec channel = {
		.type = IIO_VOLTAGE,
		.indexed = 1,
		.channel = index,
		.scan_index = index,
		.scan_type = {
			.sign = 'u',
			.realbits = bits,
			.storagebits = 16,
		},
	.info_mask_separate = BIT(IIO_CHAN_INFO_RAW),
	.info_mask_shared_by_type = BIT(IIO_CHAN_INFO_SCALE),
	.info_mask_separate_available = BIT(IIO_CHAN_INFO_RAW),
	.datasheet_name = id,
	};
	return channel;
}

static void aic_gpai_channels_init(struct aic_gpai_dev *gpai_dev,
				   struct iio_chan_spec channels[],
				   int num_channels, int bits)
{
	char *id;

	for (int i = 0; i < num_channels; i++) {
		snprintf(gpai_dev->chan_name[i], sizeof(gpai_dev->chan_name[i]), "adc%d", i);
		id = gpai_dev->chan_name[i];
		channels[i] = gpai_channel(i, id, bits);
	}

	channels[num_channels] = (struct iio_chan_spec) {
		.event_spec = aic_gpai_event,
		.num_event_specs = ARRAY_SIZE(aic_gpai_event),
		.scan_index = num_channels,
	};
}

/* The last element will save the IIO event data */
static struct iio_chan_spec aic_gpai_iio_channels[AIC_GPAI_CH_NUM + 1];

#if defined(CONFIG_ARTINCHIP_GPAI_V20)
static const struct aic_gpai_data aic_gpai_v20_data = {
	.bit_width = AIC_GPAI_BIT_WIDTH,
	.channels = aic_gpai_iio_channels,
	.num_channels = AIC_GPAI_CH_NUM,
	.fifo_depth = {32, 32, 8, 8,    8, 8, 8, 8,    8, 8},
};
#endif
#if defined(CONFIG_ARTINCHIP_GPAI_V21)
static const struct aic_gpai_data aic_gpai_v21_data = {
	.bit_width = AIC_GPAI_BIT_WIDTH,
	.channels = aic_gpai_iio_channels,
	.num_channels = AIC_GPAI_CH_NUM,
	.fifo_depth = {32, 32, 8, 8,    8, 8, 8, 8,
			8,  8, 8, 8,    8, 8, 8, 8,
			8,  8, 8, 8,    8, 8, 8, 8},
};
#endif
#if defined(CONFIG_ARTINCHIP_GPAI_V22)
static const struct aic_gpai_data aic_gpai_v22_data = {
	.bit_width = AIC_GPAI_BIT_WIDTH,
	.channels = aic_gpai_iio_channels,
	.num_channels = AIC_GPAI_CH_NUM,
	.fifo_depth = {32, 32, 8, 8,    8, 8, 8, 8,
			8,  8, 8, 8,    8, 8, 8, 8},
};
#endif

static const int aic_gpai_12adc_raw_available[] = {
	GPAI_ADC_DATA_MIN, GPAI_ADC_DATA_STEP, GPAI_INVALID_DATA_12BIT,
};

static const int aic_gpai_14adc_raw_available[] = {
	GPAI_ADC_DATA_MIN, GPAI_ADC_DATA_STEP, GPAI_INVALID_DATA_14BIT,
};

const struct aic_gpai_ops gpai_ops_12bit = {
	gpai_adc_sel_enable_12bit,
	gpai_chndata_read_12bit,
	aic_gpai_12adc_raw_available,
};

const struct aic_gpai_ops gpai_ops_14bit = {
	gpai_adc_sel_enable_14bit,
	gpai_chndata_read_14bit,
	aic_gpai_14adc_raw_available,
};

static int aic_gpai_read_avail(struct iio_dev *iodev,
			     struct iio_chan_spec const *chan,
			     const int **vals, int *type, int *length,
			     long mask)
{
	struct aic_gpai_dev *gpai = iio_priv(iodev);

	switch (mask) {
	case IIO_CHAN_INFO_RAW:
		*vals = gpai->ops->gpai_raw_available;
		*type = IIO_VAL_INT;
		return IIO_AVAIL_RANGE;
	default:
		return -EINVAL;
	}
}

static const struct iio_info aic_gpai_iio_info = {
	.read_raw = aic_gpai_read_raw,
	.read_avail = aic_gpai_read_avail,
};


static const struct of_device_id aic_gpai_match[] = {
#if defined(CONFIG_ARTINCHIP_GPAI_V20)
	{
		.compatible = "artinchip,aic-gpai-v2.0",
		.data = &aic_gpai_v20_data,
	},
#endif
#if defined(CONFIG_ARTINCHIP_GPAI_V21)
	{
		.compatible = "artinchip,aic-gpai-v2.1",
		.data = &aic_gpai_v21_data,
	},
#endif
#if defined(CONFIG_ARTINCHIP_GPAI_V22)
	{
		.compatible = "artinchip,aic-gpai-v2.2",
		.data = &aic_gpai_v22_data,
	},
#endif
	{},
};
MODULE_DEVICE_TABLE(of, aic_gpai_match);

static void gpai_ch_get_adc_mode(struct aic_gpai_dev *gpai, u32 ch,
					struct iio_dev *iodev)
{
	struct aic_gpai_ch *chan = &gpai->chan[ch];

	switch (chan->obtain_data_mode) {
	case AIC_GPAI_OBTAIN_DATA_BY_CPU:
		break;
	case AIC_GPAI_OBTAIN_DATA_BY_DMA:
		gpai_drq_enable(gpai->regs, ch, 1);
		break;
#if defined(CONFIG_ARTINCHIP_GPAI_V20)
	case AIC_GPAI_OBTAIN_DATA_BY_DO:
		break;
#endif
	}
}

#ifdef CONFIG_PM_SLEEP
static int aic_gpai_suspend(struct device *dev)
{
	struct iio_dev *iodev = dev_get_drvdata(dev);
	struct aic_gpai_dev *gpai = iio_priv(iodev);

	gpai_enable(gpai->regs, 0);

	reset_control_assert(gpai->rst);
	clk_disable_unprepare(gpai->clk);

	return 0;
}

static int aic_gpai_resume(struct device *dev)
{
	struct iio_dev *iodev = dev_get_drvdata(dev);
	struct aic_gpai_dev *gpai = iio_priv(iodev);
	int ret, i;

	ret = clk_prepare_enable(gpai->clk);
	if (ret)
		return ret;

	ret = reset_control_deassert(gpai->rst);
	if (ret)
		return ret;

	gpai_enable(gpai->regs, 1);

	for (i = 0; i < AIC_GPAI_CH_NUM; i++) {
		if (gpai->chan[i].available) {
			gpai_ch_get_adc_mode(gpai, i, iodev);
			gpai_ch_init(gpai, i);
		}
	}

	return ret;
}

static const struct dev_pm_ops aic_gpai_pm_ops = {
	SET_SYSTEM_SLEEP_PM_OPS(aic_gpai_suspend, aic_gpai_resume)
};
#endif

static void aic_gpai_dma_callback(void *data)
{
	struct aic_gpai_dev *gpai = (struct aic_gpai_dev *)data;
	u16 val;

	dmaengine_terminate_all(gpai->dma_chan[gpai->dma_triggered_chan]);

	dev_dbg(&gpai->pdev->dev, "The chan%d dma callback happened\n",
		 gpai->dma_triggered_chan);
	for (size_t i = 0; i < GPAI_DMA_BUFFER_SIZE; i = i + 4) {
		val = *((u16 *)(gpai->rx_buf + i));
		if (gpai->support_14bit && gpai->bit_width == AIC_GPAI_ADC_12BIT)
			val >>= 2;
		dev_dbg(&gpai->pdev->dev, "dma: ch%d %d", gpai->dma_triggered_chan, val);
	}
}

static int aic_gpai_dma_start(struct iio_dev *iodev)
{
	int ret, val;
	dma_cookie_t cookie;
	unsigned int trigger_chan;
	struct dma_async_tx_descriptor *desc;
	struct aic_gpai_dev *gpai = iio_priv(iodev);
	struct device *dev = &gpai->pdev->dev;

	trigger_chan = find_first_bit(iodev->active_scan_mask,
				      iodev->masklength);
	dev_dbg(dev, "The chan%d is triggered\n", trigger_chan);

	gpai->dma_triggered_chan = trigger_chan;
	gpai->config.direction = DMA_DEV_TO_MEM;
	gpai->config.src_maxburst = GPAI_SRC_RX_MAXBURST;
	gpai->config.dst_maxburst = GPAI_DST_RX_MAXBURST;
	gpai->config.src_addr = gpai->mem_res->start + GPAI_CHnDATA(trigger_chan);
	gpai->config.src_addr_width = DMA_SLAVE_BUSWIDTH_4_BYTES;
	gpai->config.dst_addr_width = DMA_SLAVE_BUSWIDTH_16_BYTES;

	ret = dmaengine_slave_config(gpai->dma_chan[trigger_chan],
				     &gpai->config);
	if (ret)
		return ret;
	gpai->buf_sz = GPAI_DMA_BUFFER_SIZE;

	desc = dmaengine_prep_slave_single(gpai->dma_chan[trigger_chan],
					   gpai->dma_buf, gpai->buf_sz,
					   DMA_DEV_TO_MEM, DMA_PREP_INTERRUPT);
	if (!desc)
		return -EBUSY;
	desc->callback = aic_gpai_dma_callback;
	desc->callback_param = gpai;
	cookie = dmaengine_submit(desc);
	ret = dma_submit_error(cookie);
	if (ret) {
		dmaengine_terminate_sync(gpai->dma_chan[trigger_chan]);
		return ret;
	}
	/* Issue pending DMA requests */
	dma_async_issue_pending(gpai->dma_chan[trigger_chan]);

	val = readl(gpai->regs + GPAI_CHnCR(gpai->dma_triggered_chan));
	val |= GPAI_CHnCR_PERIOD_SAMPLE_EN;
	writel(val, gpai->regs + GPAI_CHnCR(gpai->dma_triggered_chan));

	return ret;
}

static int aic_gpai_buffer_postenable(struct iio_dev *indio_dev)
{
	return aic_gpai_dma_start(indio_dev);
}

static int aic_gpai_buffer_postdisable(struct iio_dev *indio_dev)
{
	int val;
	struct aic_gpai_dev *gpai = iio_priv(indio_dev);
	struct device *dev = &gpai->pdev->dev;

	dev_dbg(dev, "GPAI%d stop dma\n", gpai->dma_triggered_chan);
	val = readl(gpai->regs + GPAI_CHnCR(gpai->dma_triggered_chan));
	val &= ~GPAI_CHnCR_PERIOD_SAMPLE_EN;
	writel(val, gpai->regs + GPAI_CHnCR(gpai->dma_triggered_chan));
	dmaengine_terminate_async(gpai->dma_chan[gpai->dma_triggered_chan]);

	return 0;
}

static bool aic_gpai_buffer_validate_scan_mask(struct iio_dev *indio_dev,
					       const unsigned long *scan_mask)
{
	struct aic_gpai_dev *gpai = iio_priv(indio_dev);
	struct aic_gpai_ch *chan;
	int i;

	for_each_set_bit(i, scan_mask,
			 indio_dev->masklength) {
		chan = &gpai->chan[i];
		if (!chan->available || !gpai->dma_chan[i] ||
		    chan->obtain_data_mode != AIC_GPAI_OBTAIN_DATA_BY_DMA)
			return false;
	}
	return true;
}

static const struct iio_buffer_setup_ops aic_gpai_buffer_setup_ops = {
	.postenable = &aic_gpai_buffer_postenable,
	.postdisable = &aic_gpai_buffer_postdisable,
	.validate_scan_mask = &aic_gpai_buffer_validate_scan_mask,
};

static int aic_gpai_dma_request(struct device *dev, struct iio_dev *iodev,
				u32 ch)
{
	int ret;
	struct aic_gpai_dev *gpai = iio_priv(iodev);

	gpai->dma_chan[ch] = dma_request_chan(dev, gpai->dma_name[ch]);
	if (IS_ERR(gpai->dma_chan[ch])) {
		ret = PTR_ERR(gpai->dma_chan[ch]);
		gpai->dma_chan[ch] = NULL;
		return ret;
	}

	iodev->modes |= INDIO_BUFFER_SOFTWARE;
	iodev->setup_ops = &aic_gpai_buffer_setup_ops;

	return 0;
}

static int gpai_parse_dt(struct aic_gpai_dev *gpai, struct iio_dev *iodev)
{
	struct device *dev = &gpai->pdev->dev;
	struct device_node *child, *np = dev->of_node;
	s32 ret = 0, hla = 0;
	u32 val = 0, i = 0;

	gpai->bit_width = AIC_GPAI_ADC_12BIT;
	if (of_device_is_compatible(gpai->pdev->dev.of_node, "artinchip,aic-gpai-v2.1")) {
		gpai->support_14bit = true;
		if (of_property_read_bool(np, "aic,adc-14bit")) {
			gpai->bit_width = AIC_GPAI_ADC_14BIT;
			dev_info(dev, "GPAI selects 14 bit ADC\n");
		} else {
			dev_info(dev, "GPAI selects 12 bit ADC\n");
		}
	} else {
		gpai->support_14bit = false;
	}

	for_each_child_of_node(np, child) {
		struct aic_gpai_ch *chan = &gpai->chan[i];

		chan->id = i;
		chan->available = of_device_is_available(child);
		if (!chan->available) {
			dev_dbg(dev, "ch%d is unavailable.\n", i);
			i++;
			continue;
		}
		dev_dbg(dev, "ch%d is available\n", i);

		chan->obtain_data_mode = AIC_GPAI_OBTAIN_DATA_BY_CPU;

		ret = of_property_read_u32(child, "aic,sample-period-ms", &val);
		if (ret || val == 0) {
			dev_dbg(dev, "ch%d is single sample mode\n", i);
			chan->mode = AIC_GPAI_MODE_SINGLE;
			i++;
			continue;
		}
		chan->mode = AIC_GPAI_MODE_PERIOD;
		chan->smp_period = gpai_ms2itv(gpai, val);

		if (of_property_read_bool(child, "aic,dma-mode")) {
			chan->obtain_data_mode = AIC_GPAI_OBTAIN_DATA_BY_DMA;
			dev_info(dev, "GPAI%d: Enable DMA mode\n", i);
		}

		ret = of_property_read_u32(child, "aic,high-level-thd", &hla);
		if (ret || hla == 0) {
			dev_dbg(dev, "Invalid ch%d HLA thd, return %d\n",
				i, ret ? ret : hla);
			chan->hla_enable = false;
		} else {
			chan->hla_enable = true;
			chan->hla_thd = gpai_vol2data(hla);
			chan->hla_rm_thd =
				gpai_vol2data(GPAI_CHnLAT_HLA_RM_THD(hla));
		}

		ret = of_property_read_u32(child, "aic,low-level-thd", &val);
		if (ret || val == 0 || val >= hla) {
			dev_dbg(dev, "Invalid ch%d LLA thd, return %d\n",
				i, ret ? ret : val);
			chan->lla_enable = false;
		} else {
			chan->lla_enable = true;
			chan->lla_thd = gpai_vol2data(val);
			chan->lla_rm_thd =
				gpai_vol2data(GPAI_CHnLAT_LLA_RM_THD(val));
		}

		chan->fifo_thd = 1;
		i++;
	}

	return 0;
}

static int aic_gpai_probe(struct platform_device *pdev)
{
	struct aic_gpai_dev *gpai = NULL;
	struct iio_dev *iodev = NULL;
	const struct of_device_id *match;
	struct clk *clk;
	int ret, irq, i;

	if (!pdev->dev.of_node)
		return -ENODEV;

	iodev = devm_iio_device_alloc(&pdev->dev, sizeof(*gpai));
	if (!iodev)
		return -ENOMEM;
	gpai = iio_priv(iodev);

	match = of_match_device(aic_gpai_match, &pdev->dev);
	if (!match) {
		dev_err(&pdev->dev, "failed to match device\n");
		return -ENODEV;
	}
	gpai->data = match->data;

	gpai->regs = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(gpai->regs))
		return PTR_ERR(gpai->regs);

	gpai->mem_res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!gpai->mem_res) {
		dev_err(&pdev->dev, "unable to get gpai iomem resource\n");
	}

	clk = devm_clk_get(&pdev->dev, "pclk");
	if (IS_ERR(clk)) {
		dev_err(&pdev->dev, "Failed to get pclk\n");
		return PTR_ERR(clk);
	}
	gpai->pclk_rate = clk_get_rate(clk);
	dev_dbg(&pdev->dev, "PCLK rate %d\n", gpai->pclk_rate);

	gpai->clk = devm_clk_get(&pdev->dev, "gpai");
	if (IS_ERR(gpai->clk)) {
		dev_err(&pdev->dev, "no clock defined\n");
		return PTR_ERR(gpai->clk);
	}
	ret = clk_prepare_enable(gpai->clk);
	if (ret) {
		dev_err(&pdev->dev, "Failed to enable clk, return %d\n", ret);
		return ret;
	}

	gpai->rst = devm_reset_control_get_optional_shared(&pdev->dev, NULL);
	if (IS_ERR(gpai->rst)) {
		ret = PTR_ERR(gpai->rst);
		goto disable_clk;
	}
	reset_control_deassert(gpai->rst);

	irq = platform_get_irq(pdev, 0);
	if (irq < 0) {
		dev_err(&pdev->dev, "Failed to get irq, return %d\n", irq);
		ret = irq;
		goto disable_rst;
	}

	ret = devm_request_irq(&pdev->dev, irq, aic_gpai_isr,
			       0, AIC_GPAI_NAME, gpai);
	if (ret < 0) {
		dev_err(&pdev->dev, "Failed to request IRQ %d\n", irq);
		goto disable_rst;
	}
	gpai->irq = irq;
	gpai->pdev = pdev;

	ret = sysfs_create_files(&pdev->dev.kobj, aic_gpai_attr);
	if (ret)
		goto disable_rst;

	aic_gpai_channels_init(gpai, aic_gpai_iio_channels, AIC_GPAI_CH_NUM, AIC_GPAI_BIT_WIDTH);

	platform_set_drvdata(pdev, iodev);
	gpai_parse_dt(gpai, iodev);

	if (gpai->bit_width == AIC_GPAI_ADC_12BIT)
		gpai->ops = &gpai_ops_12bit;
	else
		gpai->ops = &gpai_ops_14bit;

	if (gpai->support_14bit)
		gpai->ops->gpai_adc_sel_enable(gpai->regs);

	gpai_enable(gpai->regs, 1);
	ret = device_property_read_string_array(&pdev->dev, "dma-names",
						gpai->dma_name,
						AIC_GPAI_CH_NUM);
	if (ret < 0) {
		dev_err(&pdev->dev, "Failed to get dma-names\n");
	}

	iodev->name = AIC_GPAI_NAME;
	iodev->dev.parent = &pdev->dev;
	iodev->dev.of_node = pdev->dev.of_node;
	iodev->info = &aic_gpai_iio_info;
	iodev->modes = INDIO_DIRECT_MODE;

	iodev->channels = gpai->data->channels;
	iodev->num_channels = gpai->data->num_channels;

	for (i = 0; i < AIC_GPAI_CH_NUM; i++) {
		if (gpai->chan[i].available)
			aic_gpai_dma_request(&pdev->dev, iodev, i);
	}
	gpai->rx_buf = dma_alloc_coherent(&pdev->dev,
					  GPAI_DMA_BUFFER_SIZE, &gpai->dma_buf,
					  GFP_KERNEL);
	if (!gpai->rx_buf) {
		ret = -ENOMEM;
		goto release_channel;
	}

#ifdef CONFIG_IIO_TRIGGERED_BUFFER
	ret = devm_iio_triggered_buffer_setup(&pdev->dev, iodev,
					      &iio_pollfunc_store_time, NULL,
					      &aic_gpai_buffer_setup_ops);
	if (ret) {
		dev_err(&pdev->dev, "IIO buffer setup failed\n");
		goto free_coherent;
	}
#endif

	ret = iio_device_register(iodev);
	if (ret)
		goto free_coherent;

	for (i = 0; i < AIC_GPAI_CH_NUM; i++) {
		if (gpai->chan[i].available) {
			gpai_ch_get_adc_mode(gpai, i, iodev);
			gpai_ch_init(gpai, i);
		}
	}

	dev_info(&pdev->dev, "ArtInChip GPAI Loaded.\n");
	return 0;

free_coherent:
	dma_free_coherent(&pdev->dev, GPAI_DMA_BUFFER_SIZE, gpai->rx_buf, gpai->dma_buf);
release_channel:
	for (i = 0; i < AIC_GPAI_CH_NUM; i++) {
		if (gpai->dma_chan[i] != NULL)
			dma_release_channel(gpai->dma_chan[i]);
	}
	sysfs_remove_files(&pdev->dev.kobj, aic_gpai_attr);
disable_rst:
	reset_control_assert(gpai->rst);
disable_clk:
	clk_disable_unprepare(gpai->clk);

	return ret;
}

static int aic_gpai_remove(struct platform_device *pdev)
{
	struct iio_dev *iodev = platform_get_drvdata(pdev);
	struct aic_gpai_dev *gpai = iio_priv(iodev);
	int i;

	iio_device_unregister(iodev);
	gpai_enable(gpai->regs, 0);

	dma_free_coherent(&pdev->dev, GPAI_DMA_BUFFER_SIZE, gpai->rx_buf, gpai->dma_buf);
	for (i = 0; i < AIC_GPAI_CH_NUM; i++) {
		if (gpai->dma_chan[i] != NULL)
			dma_release_channel(gpai->dma_chan[i]);
	}
	sysfs_remove_files(&pdev->dev.kobj, aic_gpai_attr);
	reset_control_assert(gpai->rst);
	clk_disable_unprepare(gpai->clk);
	return 0;
}


static struct platform_driver aic_gpai_driver = {
	.probe		= aic_gpai_probe,
	.remove		= aic_gpai_remove,
	.driver		= {
		.name	= AIC_GPAI_NAME,
		.of_match_table = aic_gpai_match,
#ifdef CONFIG_PM_SLEEP
		.pm	= &aic_gpai_pm_ops,
#endif
	},
};
module_platform_driver(aic_gpai_driver);

MODULE_DESCRIPTION("GPAI driver of ArtInChip SoC");
MODULE_LICENSE("GPL");
