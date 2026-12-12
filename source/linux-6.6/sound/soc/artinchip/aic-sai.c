// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Copyright (c) 2025-2026 Artinchip Inc.
 */
#include <linux/clk.h>
#include <linux/reset.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/dmaengine.h>
#include <linux/of_device.h>
#include <linux/module.h>
#include <linux/pm_runtime.h>
#include <sound/dmaengine_pcm.h>
#include <sound/soc.h>
#include <sound/soc-dai.h>
#include <sound/pcm_params.h>
#include <linux/of_address.h>

/* The register definition of SAI */
#define SAI_CTL			0x000
#define SAI_TX_FMT0		0x004
#define SAI_TX_FMT1		0x008
#define SAI_RX_FMT0		0x00C
#define SAI_RX_FMT1		0x010
#define SAI_INT_STS		0x014
#define SAI_INT_EN		0x018
#define SAI_FIFO_CTL		0x01C
#define SAI_CLK_DIV		0x024
#define SAI_CH_CFG		0x030
#define SAI_TX0CH_SEL		0x034
#define SAI_TX1CH_SEL		0x038
#define SAI_TX2CH_SEL		0x03C
#define SAI_TX3CH_SEL		0x040
#define SAI_TX0CH_MAP0		0x044
#define SAI_TX0CH_MAP1		0x048
#define SAI_TX1CH_MAP0		0x04C
#define SAI_TX1CH_MAP1		0x050
#define SAI_TX2CH_MAP0		0x054
#define SAI_TX2CH_MAP1		0x058
#define SAI_TX3CH_MAP0		0x05C
#define SAI_TX3CH_MAP1		0x060
#define SAI_RX0CH_SEL		0x064
#define SAI_RX1CH_SEL		0x068
#define SAI_RX2CH_SEL		0x06C
#define SAI_RX3CH_SEL		0x070
#define SAI_RX0CH_MAP0		0x074
#define SAI_RX0CH_MAP1		0x078
#define SAI_RX1CH_MAP0		0x07C
#define SAI_RX1CH_MAP1		0x080
#define SAI_RX2CH_MAP0		0x084
#define SAI_RX2CH_MAP1		0x088
#define SAI_RX3CH_MAP0		0x08C
#define SAI_RX3CH_MAP1		0x090
#define SAI_TXFIFO_STS		0x094
#define SAI_RXFIFO_STS		0x098
#define SAI_TXFIFO0		0x100
#define SAI_TXFIFO1		0x104
#define SAI_TXFIFO2		0x108
#define SAI_TXFIFO3		0x10C
#define SAI_RXFIFO0		0x110
#define SAI_RXFIFO1		0x114
#define SAI_RXFIFO2		0x118
#define SAI_RXFIFO3		0x11C
#define SAI_TX0_CNT		0x120
#define SAI_TX1_CNT		0x124
#define SAI_TX2_CNT		0x128
#define SAI_TX3_CNT		0x12C
#define SAI_RX0_CNT		0x130
#define SAI_RX1_CNT		0x134
#define SAI_RX2_CNT		0x138
#define SAI_RX3_CNT		0x13C
#define SAI_VERSION		0xFFC
#define AIC_SAI_MAX_CHANS	4

/* MAP OFFSET */
#define SAI_TX_MAP0(n)		(SAI_TX0CH_MAP0 + 8 * (n))
#define SAI_TX_MAP1(n)		(SAI_TX0CH_MAP1 + 8 * (n))
#define SAI_RX_MAP0(n)		(SAI_RX0CH_MAP0 + 8 * (n))
#define SAI_RX_MAP1(n)		(SAI_RX0CH_MAP1 + 8 * (n))
/* CHANNEL OFFSET */
#define SAI_TXCH_SEL(n)		(SAI_TX0CH_SEL + 4 * (n))
#define SAI_RXCH_SEL(n)		(SAI_RX0CH_SEL + 4 * (n))
/* FIFO OFFSET */
#define SAI_TXFIFO(n)		(SAI_TXFIFO0 + 4 * (n))
#define SAI_RXFIFO(n)		(SAI_RXFIFO0 + 4 * (n))
/* CNT OFFSET */
#define SAI_TX_CNT(n)		(SAI_TX0_CNT + 4 * (n))
#define SAI_RX_CNT(n)		(SAI_RX0_CNT + 4 * (n))

/* The field definition of SAI_CTL */
#define SAI_CTL_TX_BCLK_MASK			BIT(31)
#define SAI_CTL_TX_BCLK_MASTER			(1 << 31)
#define SAI_CTL_TX_BCLK_SLAVE			(0 << 31)
#define SAI_CTL_TX_LRCK_MASK			BIT(30)
#define SAI_CTL_TX_LRCK_MASTER			(1 << 30)
#define SAI_CTL_TX_LRCK_SLAVE			(0 << 30)
#define SAI_CTL_TX_MODE_SEL_MASK		GENMASK(29, 28)
#define SAI_CTL_TX_PCM_MODE			(0 << 28)
#define SAI_CTL_TX_LEFT_MODE			(1 << 28)
#define SAI_CTL_TX_RIGHT_J_MODE			(2 << 28)
#define SAI_CTL_DOUT_EN_MASK			GENMASK(27, 24)
#define SAI_CTL_DOUT_EN(n)			BIT((n) + 24)
#define SAI_CTL_DOUT_MUTE_MASK			GENMASK(23, 20)
#define SAI_CTL_DOUT0_MUTE			BIT(20)
#define SAI_CTL_DOUT1_MUTE			BIT(21)
#define SAI_CTL_DOUT2_MUTE			BIT(22)
#define SAI_CTL_DOUT3_MUTE			BIT(23)
#define SAI_CTL_RX_BCLK_MASK			BIT(15)
#define SAI_CTL_RX_BCLK_MASTER			(1 << 15)
#define SAI_CTL_RX_BCLK_SLAVE			(0 << 15)
#define SAI_CTL_RX_LRCK_MASK			BIT(14)
#define SAI_CTL_RX_LRCK_MASTER			(1 << 14)
#define SAI_CTL_RX_LRCK_SLAVE			(0 << 14)
#define SAI_CTL_RX_MODE_SEL_MASK		GENMASK(13, 12)
#define SAI_CTL_RX_PCM_MODE			(0 << 12)
#define SAI_CTL_RX_LEFT_MODE			(1 << 12)
#define SAI_CTL_RX_RGIHT_J_MODE			(2 << 12)
#define SAI_CTL_LOOP_MASK			GENMASK(7, 4)
#define SAI_CTL_LOOPBACK0			(0 << 4)
#define SAI_CTL_LOOPBACK1			(1 << 4)
#define SAI_CTL_LOOPBACK2			(2 << 4)
#define SAI_CTL_LOOPBACK3			(3 << 4)
#define SAI_CTL_LOOPBACK4			(4 << 4)
#define SAI_CTL_TXEN				BIT(2)
#define SAI_CTL_RXEN				BIT(1)
#define SAI_CTL_GEN				BIT(0)

/* The field definition of SAI_TX_FMT0 */
#define SAI_TX_FMT0_PCM_LONG_FRAME		BIT(30)
#define SAI_TX_FMT0_LRCK_POLARITY_MASK		BIT(19)
#define SAI_TX_FMT0_LRCK_POLARITY_INVERTED	(1 << 19)
#define SAI_FMT0_LRCK_PERIOD_MAX		1024
#define SAI_TX_FMT0_LRCK_PERIOD_MASK		GENMASK(17, 8)
#define SAI_TX_FMT0_LRCK_PERIOD(wid)		((wid) << 8)
#define SAI_TX_FMT0_BCLK_POLARITY_MASK		BIT(7)
#define SAI_TX_FMT0_BCLK_POLARITY_INVERTED	(1 << 7)
#define SAI_TX_FMT0_SR_MASK			GENMASK(6, 4)
#define SAI_TX_FMT0_SR(sr)			((sr) << 4)
#define SAI_TX_FMT0_SW_MASK			GENMASK(2, 0)
#define SAI_TX_FMT0_SW(sw)			((sw) << 0)

/* The field definition of SAI_TX_FMT1 */
#define SAI_TX_FMT1_TX_LSB			BIT(6)
#define SAI_TX_FMT1_SEXT_MASK			GENMASK(5, 4)
#define SAI_TX_FMT1_SEXT_ZEROS_LSB		(0 << 4)
#define SAI_TX_FMT1_SEXT_MSB			(1 << 4)
#define SAI_TX_FMT1_SEXT_TRANS0			(3 << 4)
#define SAI_TX_FMT1_TX_PDM_MASK			GENMASK(1, 0)
#define SAI_TX_FMT1_TX_PDM_LINEAR		(0 << 0)
#define SAI_TX_FMT1_TX_PDM_ALAW			(2 << 0)
#define SAI_TX_FMT1_TX_PDM_ULAW			(3 << 0)

/* The field definition of SAI_RX_FMT0 */
#define SAI_RX_FMT0_PCM_LONG_FRAME		BIT(30)
#define SAI_RX_FMT0_LRCK_POLARITY_MASK		BIT(19)
#define SAI_RX_FMT0_LRCK_POLARITY_INVERTED	(1 << 19)
#define SAI_RX_FMT0_LRCK_PERIOD_MASK		GENMASK(17, 8)
#define SAI_RX_FMT0_LRCK_PERIOD(wid)		((wid) << 8)
#define SAI_RX_FMT0_BCLK_POLARITY_MASK		BIT(7)
#define SAI_RX_FMT0_BCLK_POLARITY_INVERTED	(1 << 7)
#define SAI_RX_FMT0_SR_MASK			GENMASK(6, 4)
#define SAI_RX_FMT0_SR(sr)			((sr) << 4)
#define SAI_RX_FMT0_SW_MASK			GENMASK(2, 0)
#define SAI_RX_FMT0_SW(sw)			((sw) << 0)

/* The field definition of SAI_RX_FMT1 */
#define SAI_RX_FMT1_RX_LSB			BIT(6)
#define SAI_RX_FMT1_SEXT_MASK			GENMASK(5, 4)
#define SAI_RX_FMT1_SEXT_ZEROS_LSB		(0 << 4)
#define SAI_RX_FMT1_SEXT_MSB			(1 << 4)
#define SAI_RX_FMT1_SEXT_TRANS0			(3 << 4)
#define SAI_RX_FMT1_RX_PDM_MASK			GENMASK(1, 0)
#define SAI_RX_FMT1_RX_PDM_LINEAR		(0 << 0)
#define SAI_RX_FMT1_RX_PDM_ALAW			(2 << 0)
#define SAI_RX_FMT1_RX_PDM_ULAW			(3 << 0)

/* The field definition of SAI_INT_STS */
#define SAI_INT_STS_TXU_INT3			BIT(30)
#define SAI_INT_STS_TXO_INT3			BIT(29)
#define SAI_INT_STS_TXE_INT3			BIT(28)
#define SAI_INT_STS_TXU_INT2			BIT(26)
#define SAI_INT_STS_TXO_INT2			BIT(25)
#define SAI_INT_STS_TXE_INT2			BIT(24)
#define SAI_INT_STS_TXU_INT1			BIT(22)
#define SAI_INT_STS_TXO_INT1			BIT(21)
#define SAI_INT_STS_TXE_INT1			BIT(20)
#define SAI_INT_STS_TXU_INT0			BIT(18)
#define SAI_INT_STS_TXO_INT0			BIT(17)
#define SAI_INT_STS_TXE_INT0			BIT(16)
#define SAI_INT_STS_RXU_INT3			BIT(14)
#define SAI_INT_STS_RXO_INT3			BIT(13)
#define SAI_INT_STS_RXA_INT3			BIT(12)
#define SAI_INT_STS_RXU_INT2			BIT(10)
#define SAI_INT_STS_RXO_INT2			BIT(9)
#define SAI_INT_STS_RXA_INT2			BIT(8)
#define SAI_INT_STS_RXU_INT1			BIT(6)
#define SAI_INT_STS_RXO_INT1			BIT(5)
#define SAI_INT_STS_RXA_INT1			BIT(4)
#define SAI_INT_STS_RXU_INT0			BIT(2)
#define SAI_INT_STS_RXO_INT0			BIT(1)
#define SAI_INT_STS_RXA_INT0			BIT(0)

/* The field definition of SAI_INT_EN */
#define SAI_INT_EN_TX_DRQ(n)			BIT((n) * 4 + 19)
#define SAI_INT_EN_RX_DRQ(n)			BIT((n) * 4 + 3)

/* The field definition of SAI_FIFO_CTL */
#define SAI_FIFO_CTL_FTX(n)			BIT((n) + 28)
#define SAI_FIFO_CTL_FRX(n)			BIT((n) + 24)
#define SAI_FIFO_CTL_TXTL_MASK			GENMASK(18, 12)
#define SAI_FIFO_CTL_TXTL(threshold)		((threshold) << 12)
#define SAI_FIFO_CTL_RXTL_MASK			GENMASK(9, 4)
#define SAI_FIFO_CTL_RXTL(threshold)		((threshold) << 4)
#define SAI_FIFO_CTL_TXIM			BIT(2)
#define SAI_FIFO_CTL_RXOM_MASK			GENMASK(1, 0)
#define SAI_FIFO_CTL_RXOM(mode)			((mode) << 0)

/* The field definition of SAI_CLK_DIV */
#define SAI_CLK_DIV_TX_BCLKDIV_MASK		GENMASK(15, 12)
#define SAI_CLK_DIV_TX_BCLKDIV(bdiv)		((bdiv) << 12)
#define SAI_CLK_DIV_RX_BCLKDIV_MASK		GENMASK(11, 8)
#define SAI_CLK_DIV_RX_BCLKDIV(bdiv)		((bdiv) << 8)
#define SAI_CLK_DIV_MCLKO_EN			BIT(4)
#define SAI_CLK_DIV_MCLKDIV_MASK		GENMASK(3, 0)
#define SAI_CLK_DIV_MCLKDIV(mdiv)		((mdiv) << 0)

/* The field definition of SAI_CH_CFG */
#define SAI_CH_CFG_TX_SLOT_HIZ			BIT(9)
#define SAI_CH_CFG_TX_HIGH_RESISTABCE_STATE	BIT(8)
#define SAI_CH_CFG_RX_SLOT_NUM_MASK		GENMASK(7, 4)
#define SAI_CH_CFG_RX_SLOT_NUM(num)		((num - 1) << 4)
#define SAI_CH_CFG_TX_SLOT_NUM_MASK		GENMASK(3, 0)
#define SAI_CH_CFG_TX_SLOT_NUM(num)		((num - 1) << 0)

/* The field definition of SAI_TXCH_SEL */
#define SAI_TXCH_SEL_TX_OFFSET_MASK		GENMASK(21, 20)
#define SAI_TXCH_SEL_TX_OFFSET_BCLK(ofset)	((ofset) << 20)
#define SAI_TXCH_SEL_TX_CHSEL_MASK		GENMASK(19, 16)
#define SAI_TXCH_SEL_TX_CHSEL(num)		(((num) - 1) << 16)
#define SAI_TXCH_SEL_TX_CHEN_MASK		GENMASK(15, 0)
#define SAI_TXCH_SEL_TX_CHEN(ch)		((1 << (ch)) - 1)

/* The field definition of SAI_TXCH_MAP0 */
#define SAI_TXCH_MAP0_CHMAP_MASK(ch)		GENMASK(((ch) - 8) * 4 + 3, (ch) - 8)
#define SAI_TXCH_MAP0_CHMAP(ch, chmap)		((chmap) << ((ch) - 8) * 4)

/* The field definition of SAI_TXCH_MAP1 */
#define SAI_TXCH_MAP1_CHMAP_MASK(ch)		GENMASK((ch) * 4 + 3, (ch) * 4)
#define SAI_TXCH_MAP1_CHMAP(ch, chmap)		((chmap) << ((ch) * 4))

/* The field definition of SAI_RXCH_SEL */
#define SAI_RXCH_SEL_RX_OFFSET_MASK		GENMASK(21, 20)
#define SAI_RXCH_SEL_RX_OFFSET(ofset)		((ofset) << 20)
#define SAI_RXCH_SEL_RX_CHSEL_MASK		GENMASK(19, 16)
#define SAI_RXCH_SEL_RX_CHSEL(num)		(((num) - 1) << 16)

/* The field definition of SAI_RXCH_MAP0 */
#define SAI_RXCH_MAP0_CHMAP_MASK(ch)		GENMASK(((ch) - 8) * 4 + 3, (ch) - 8)
#define SAI_RXCH_MAP0_CHMAP(ch, chmap)		((chmap) << ((ch) - 8) * 4)

/* The field definition of SAI_RXCH_MAP1 */
#define SAI_RXCH_MAP1_CHMAP_MASK(ch)		GENMASK((ch) * 4 + 3, (ch) * 4)
#define SAI_RXCH_MAP1_CHMAP(ch, chmap)		((chmap) << ((ch) * 4))

#define SAI_DEFAULT_CLK_RATE			24576000

struct aic_sai {
	struct clk *clk;
	struct reset_control *rst;
	struct regmap *regmap;
	struct snd_dmaengine_dai_dma_data playback_dma_data;
	struct snd_dmaengine_dai_dma_data capture_dma_data;
	unsigned int mclk_freq;
	unsigned int bclk_ratio;
	unsigned int format;
	unsigned int slots;
	unsigned int slot_width;
	u8 sai_id;
	int loopback_channel;
};

struct aic_sai_clk_div {
	u8 div;
	u8 val;
};

static const struct aic_sai_clk_div sai_bmclk_div[] = {
		{ .div = 1,   .val = 1 },
		{ .div = 2,   .val = 2 },
		{ .div = 4,   .val = 3 },
		{ .div = 6,   .val = 4 },
		{ .div = 8,   .val = 5 },
		{ .div = 12,  .val = 6 },
		{ .div = 16,  .val = 7 },
		{ .div = 24,  .val = 8 },
		{ .div = 32,  .val = 9 },
		{ .div = 48,  .val = 10 },
		{ .div = 64,  .val = 11 },
		{ .div = 96,  .val = 12 },
		{ .div = 128, .val = 13 },
		{ .div = 176, .val = 14 },
		{ .div = 192, .val = 15 },
};

static void aic_sai_set_lrck_period(struct aic_sai *sai, unsigned int ratio,
							unsigned char stream)
{

	switch (sai->format & SND_SOC_DAIFMT_FORMAT_MASK) {
	case SND_SOC_DAI_FORMAT_I2S:
	case SND_SOC_DAI_FORMAT_LEFT_J:
	case SND_SOC_DAI_FORMAT_RIGHT_J:
		if (stream == SNDRV_PCM_STREAM_PLAYBACK) {
			regmap_update_bits(sai->regmap, SAI_TX_FMT0,
						SAI_TX_FMT0_LRCK_PERIOD_MASK,
						SAI_TX_FMT0_LRCK_PERIOD(ratio / 2 - 1));
		} else {
			regmap_update_bits(sai->regmap, SAI_RX_FMT0,
						SAI_RX_FMT0_LRCK_PERIOD_MASK,
						SAI_RX_FMT0_LRCK_PERIOD(ratio / 2 - 1));
		}
		break;
	case SND_SOC_DAI_FORMAT_DSP_A:
		if (stream == SNDRV_PCM_STREAM_PLAYBACK) {
			regmap_update_bits(sai->regmap, SAI_TX_FMT0,
						SAI_TX_FMT0_LRCK_PERIOD_MASK,
						SAI_TX_FMT0_LRCK_PERIOD(ratio - 1));
			regmap_update_bits(sai->regmap, SAI_TX_FMT0,
						SAI_TX_FMT0_LRCK_POLARITY_INVERTED,
						SAI_TX_FMT0_LRCK_POLARITY_INVERTED);
		} else {
			regmap_update_bits(sai->regmap, SAI_RX_FMT0,
						SAI_RX_FMT0_LRCK_PERIOD_MASK,
						SAI_RX_FMT0_LRCK_PERIOD(ratio - 1));
			regmap_update_bits(sai->regmap, SAI_RX_FMT0,
						SAI_RX_FMT0_LRCK_POLARITY_INVERTED,
						SAI_RX_FMT0_LRCK_POLARITY_INVERTED);
		}
		break;
	case SND_SOC_DAI_FORMAT_DSP_B:
		if (stream == SNDRV_PCM_STREAM_PLAYBACK) {
			regmap_update_bits(sai->regmap, SAI_TX_FMT0,
						SAI_TX_FMT0_LRCK_PERIOD_MASK,
						SAI_TX_FMT0_LRCK_PERIOD(ratio - 1));
			regmap_update_bits(sai->regmap, SAI_TX_FMT0,
						SAI_TX_FMT0_LRCK_POLARITY_INVERTED,
						SAI_TX_FMT0_LRCK_POLARITY_INVERTED);
			regmap_update_bits(sai->regmap, SAI_TX_FMT0,
						SAI_TX_FMT0_PCM_LONG_FRAME,
						SAI_TX_FMT0_PCM_LONG_FRAME);
		} else {
			regmap_update_bits(sai->regmap, SAI_RX_FMT0,
						SAI_RX_FMT0_LRCK_PERIOD_MASK,
						SAI_RX_FMT0_LRCK_PERIOD(ratio - 1));
			regmap_update_bits(sai->regmap, SAI_RX_FMT0,
						SAI_RX_FMT0_LRCK_POLARITY_INVERTED,
						SAI_RX_FMT0_LRCK_POLARITY_INVERTED);
			regmap_update_bits(sai->regmap, SAI_RX_FMT0,
						SAI_RX_FMT0_PCM_LONG_FRAME,
						SAI_RX_FMT0_PCM_LONG_FRAME);
		}
		break;
	default:
		if (stream == SNDRV_PCM_STREAM_PLAYBACK) {
			regmap_update_bits(sai->regmap, SAI_TX_FMT0,
						SAI_TX_FMT0_LRCK_PERIOD_MASK,
						SAI_TX_FMT0_LRCK_PERIOD(ratio - 1));
		} else {
			regmap_update_bits(sai->regmap, SAI_RX_FMT0,
						SAI_RX_FMT0_LRCK_PERIOD_MASK,
						SAI_RX_FMT0_LRCK_PERIOD(ratio - 1));
		}
		break;
	}
}

static int aic_sai_set_sysclk(struct snd_soc_dai *dai, int clk_id,
					unsigned int freq, int dir)
{
	struct aic_sai *sai = snd_soc_dai_get_drvdata(dai);

	if (clk_id != 0)
		return -EINVAL;

	sai->mclk_freq = freq;
	return 0;
}

static int aic_sai_set_bclk_ratio(struct snd_soc_dai *dai,
					unsigned int ratio)
{
	struct aic_sai *sai = snd_soc_dai_get_drvdata(dai);

	if (ratio > SAI_FMT0_LRCK_PERIOD_MAX) {
		dev_err(dai->dev, "Unsupported bclk ratio\n");
		return -EINVAL;
	}

	sai->bclk_ratio = ratio;
	return 0;
}

static int aic_sai_set_fmt(struct snd_soc_dai *dai, unsigned int fmt)
{
	struct aic_sai *sai = snd_soc_dai_get_drvdata(dai);
	u32 tx_val = 0;
	u32 rx_val = 0;

	switch (fmt & SND_SOC_DAIFMT_CLOCK_PROVIDER_MASK) {
	case SND_SOC_DAIFMT_CBP_CFP:
		tx_val = SAI_CTL_TX_BCLK_SLAVE | SAI_CTL_TX_LRCK_SLAVE;
		rx_val = SAI_CTL_RX_BCLK_SLAVE | SAI_CTL_RX_LRCK_SLAVE;
		break;
	case SND_SOC_DAIFMT_CBC_CFP:
		tx_val = SAI_CTL_TX_BCLK_SLAVE | SAI_CTL_TX_LRCK_MASTER;
		rx_val = SAI_CTL_RX_BCLK_SLAVE | SAI_CTL_RX_LRCK_MASTER;
		break;
	case SND_SOC_DAIFMT_CBP_CFC:
		tx_val = SAI_CTL_TX_BCLK_MASTER | SAI_CTL_TX_LRCK_SLAVE;
		rx_val = SAI_CTL_RX_BCLK_MASTER | SAI_CTL_RX_LRCK_SLAVE;
		break;
	case SND_SOC_DAIFMT_CBC_CFC:
		tx_val = SAI_CTL_TX_BCLK_MASTER | SAI_CTL_TX_LRCK_MASTER;
		rx_val = SAI_CTL_RX_BCLK_MASTER | SAI_CTL_RX_LRCK_MASTER;
		break;
	default:
		dev_err(dai->dev, "Unsupported master or slave mode of SAI\n");
		return -EINVAL;
	}

	regmap_update_bits(sai->regmap, SAI_CTL,
			SAI_CTL_TX_LRCK_MASK | SAI_CTL_TX_BCLK_MASK, tx_val);
	regmap_update_bits(sai->regmap, SAI_CTL,
			SAI_CTL_RX_LRCK_MASK | SAI_CTL_RX_BCLK_MASK, rx_val);

	/* Set SAI BCLK and LRCK Polarity */
	switch (fmt & SND_SOC_DAIFMT_INV_MASK) {
	case SND_SOC_DAIFMT_IB_IF:
		tx_val = SAI_TX_FMT0_BCLK_POLARITY_INVERTED | SAI_TX_FMT0_LRCK_POLARITY_INVERTED;
		rx_val = SAI_RX_FMT0_BCLK_POLARITY_INVERTED | SAI_RX_FMT0_LRCK_POLARITY_INVERTED;
		break;
	case SND_SOC_DAIFMT_IB_NF:
		tx_val = SAI_TX_FMT0_BCLK_POLARITY_INVERTED;
		rx_val = SAI_RX_FMT0_BCLK_POLARITY_INVERTED;
		break;
	case SND_SOC_DAIFMT_NB_IF:
		tx_val = SAI_TX_FMT0_LRCK_POLARITY_INVERTED;
		rx_val = SAI_RX_FMT0_LRCK_POLARITY_INVERTED;
		break;
	case SND_SOC_DAIFMT_NB_NF:
		tx_val = 0;
		rx_val = 0;
		break;
	default:
		dev_err(dai->dev, "Unsupported bclk/lrck polarity of SAI\n");
		return -EINVAL;
	}

	regmap_update_bits(sai->regmap, SAI_TX_FMT0,
				SAI_TX_FMT0_LRCK_POLARITY_MASK |
				SAI_TX_FMT0_BCLK_POLARITY_MASK, tx_val);
	regmap_update_bits(sai->regmap, SAI_RX_FMT0,
				SAI_RX_FMT0_LRCK_POLARITY_MASK |
				SAI_RX_FMT0_BCLK_POLARITY_MASK, rx_val);

	/* Set Transfer Mode Selection */
	switch (fmt & SND_SOC_DAIFMT_FORMAT_MASK) {
	case SND_SOC_DAI_FORMAT_DSP_A:
	case SND_SOC_DAI_FORMAT_DSP_B:
		tx_val = SAI_CTL_TX_PCM_MODE;
		rx_val = SAI_CTL_RX_PCM_MODE;
		break;
	case SND_SOC_DAI_FORMAT_I2S:
	case SND_SOC_DAI_FORMAT_LEFT_J:
		tx_val = SAI_CTL_TX_LEFT_MODE;
		rx_val = SAI_CTL_RX_LEFT_MODE;
		break;
	case SND_SOC_DAI_FORMAT_RIGHT_J:
		tx_val = SAI_CTL_TX_RIGHT_J_MODE;
		rx_val = SAI_CTL_RX_RGIHT_J_MODE;
		break;
	default:
		dev_err(dai->dev, "Unsupported transfer mode of SAI\n");
		return -EINVAL;
	}

	regmap_update_bits(sai->regmap, SAI_CTL,
				SAI_CTL_TX_MODE_SEL_MASK, tx_val);
	regmap_update_bits(sai->regmap, SAI_CTL,
				SAI_CTL_RX_MODE_SEL_MASK, rx_val);
	sai->format = fmt;
	return 0;
}

static int aic_sai_set_tdm_slot(struct snd_soc_dai *dai,
				unsigned int tx_mask, unsigned int rx_mask,
				int slots, int slot_width)
{
	struct aic_sai *sai = snd_soc_dai_get_drvdata(dai);

	if (!slots)
		return 0;

	if (tx_mask >= (1 << slots) || rx_mask >= (1 << slots)) {
		dev_err(dai->dev, "Invalid TDM slot mask\n");
		return -EINVAL;
	}

	if (slots > 16) {
		dev_err(dai->dev, "Invalid slots number: Max value is 16\n");
		return -EINVAL;
	}

	sai->slots = slots;
	sai->slot_width = slot_width;
	return 0;
}

static int aic_sai_set_chan_cfg(const struct aic_sai *sai, unsigned char stream,
						const struct snd_pcm_hw_params *params)
{
	unsigned int channels = params_channels(params);
	u32 val = 0;

	/* Set Channel Offset */
	switch (sai->format & SND_SOC_DAIFMT_FORMAT_MASK) {
	case SND_SOC_DAI_FORMAT_DSP_A:
	case SND_SOC_DAI_FORMAT_I2S:
		val = SAI_TXCH_SEL_TX_OFFSET_BCLK(1);
		break;
	case SND_SOC_DAI_FORMAT_DSP_B:
	case SND_SOC_DAI_FORMAT_LEFT_J:
	default:
		val = SAI_TXCH_SEL_TX_OFFSET_BCLK(0);
		break;
	}

	if (stream == SNDRV_PCM_STREAM_PLAYBACK) {
		/* Map the channels */
		regmap_write(sai->regmap, SAI_TX_MAP0(sai->sai_id), 0xFEDCBA98);
		regmap_write(sai->regmap, SAI_TX_MAP1(sai->sai_id), 0x76543210);
		regmap_update_bits(sai->regmap, SAI_TXCH_SEL(sai->sai_id),
					SAI_TXCH_SEL_TX_CHSEL_MASK,
					SAI_TXCH_SEL_TX_CHSEL(channels));
		/* Setting offset to select transfer mode */
		regmap_update_bits(sai->regmap, SAI_TXCH_SEL(sai->sai_id),
					SAI_TXCH_SEL_TX_OFFSET_MASK, val);
		/* Enable TX channel */
		regmap_update_bits(sai->regmap, SAI_TXCH_SEL(sai->sai_id),
					SAI_TXCH_SEL_TX_CHEN_MASK,
					SAI_TXCH_SEL_TX_CHEN(channels));
		/* Select Channels Slot Number */
		regmap_update_bits(sai->regmap, SAI_CH_CFG,
					SAI_CH_CFG_TX_SLOT_NUM_MASK,
					SAI_CH_CFG_TX_SLOT_NUM(channels));

	} else {
		regmap_write(sai->regmap, SAI_RX_MAP0(sai->sai_id), 0xFEDCBA98);
		regmap_write(sai->regmap, SAI_RX_MAP1(sai->sai_id), 0x76543210);
		regmap_update_bits(sai->regmap, SAI_RXCH_SEL(sai->sai_id),
					SAI_RXCH_SEL_RX_CHSEL_MASK,
					SAI_RXCH_SEL_RX_CHSEL(channels));
		regmap_update_bits(sai->regmap, SAI_RXCH_SEL(sai->sai_id),
					SAI_RXCH_SEL_RX_OFFSET_MASK, val);
		regmap_update_bits(sai->regmap, SAI_CH_CFG,
					SAI_CH_CFG_RX_SLOT_NUM_MASK,
					SAI_CH_CFG_RX_SLOT_NUM(channels));
	}

	return 0;
}

static int aic_sai_get_sr(struct aic_sai *sai, unsigned int width)
{
	if (width < 8 || width > 32)
		return -EINVAL;

	if (width % 4)
		return -EINVAL;

	return (width - 8) / 4 + 1;
}

static int aic_sai_get_sw(struct aic_sai *sai, unsigned int width)
{
	if (width < 8 || width > 32)
		return -EINVAL;

	if (width % 4)
		return -EINVAL;

	return (width - 8) / 4 + 1;
}

static int aic_sai_get_bclk_div(struct aic_sai *sai,
				unsigned int module_clk_rate,
				unsigned int sample_rate,
				unsigned int bclk_ratio)
{
	int i;
	const struct aic_sai_clk_div *dividers = &sai_bmclk_div[0];
	int div = module_clk_rate / sample_rate / bclk_ratio;

	for (i = 0; i < ARRAY_SIZE(sai_bmclk_div); i++) {
		const struct aic_sai_clk_div *bmdiv = &dividers[i];

		if (bmdiv->div == div)
			return bmdiv->val;
	}

	return -EINVAL;
}

static int aic_sai_get_mclk_div(struct aic_sai *sai,
				unsigned int module_clk_rate,
				unsigned int mclk_rate)
{
	int i;
	const struct aic_sai_clk_div *dividers = &sai_bmclk_div[0];
	int div = module_clk_rate / mclk_rate;

	for (i = 0; i < ARRAY_SIZE(sai_bmclk_div); i++) {
		const struct aic_sai_clk_div *bmdiv = &dividers[i];

		if (bmdiv->div == div)
			return bmdiv->val;
	}

	return -EINVAL;
}

static int aic_sai_set_clk(struct snd_soc_dai *dai,
				unsigned int sample_rate,
				unsigned int slots,
				unsigned int slot_width,
				unsigned char stream)
{
	struct aic_sai *sai = snd_soc_dai_get_drvdata(dai);
	unsigned int clk_rate;
	int bclk_div, mclk_div;
	struct clk *parent_clk;
	unsigned long freq = 0;
	int ret = 0;

	switch (sample_rate) {
	case 176400:
	case 88200:
	case 44100:
	case 22050:
	case 11025:
		clk_rate = 22579200;
		break;
	case 384000:
	case 192000:
	case 128000:
	case 96000:
	case 64000:
	case 48000:
	case 32000:
	case 24000:
	case 16000:
	case 12000:
	case 8000:
		clk_rate = 24576000;
		break;
	default:
		dev_err(dai->dev, "Unsupport sample rate: %u\n", sample_rate);
		return -EINVAL;
	}

	parent_clk = clk_get_parent(sai->clk);
	if (!parent_clk) {
		dev_err(dai->dev, "Cannot get sai parent clock\n");
		return -EINVAL;
	}

	freq = clk_get_rate(parent_clk);
	if (abs(clk_rate * 20 - freq) > 2000) {
		/* Set sai parent clock rate */
		ret = clk_set_rate(parent_clk, clk_rate * 20);
		if (ret)
			return ret;
	}

	/* Set module clock rate */
	ret = clk_set_rate(sai->clk, clk_rate);
	if (ret)
		return ret;

	/* Set bclk div */
	if (sai->bclk_ratio)
		bclk_div = aic_sai_get_bclk_div(sai, clk_rate,
					sample_rate, sai->bclk_ratio);
	else
		bclk_div = aic_sai_get_bclk_div(sai, clk_rate,
					sample_rate, slots * slot_width);

	if (bclk_div < 0) {
		dev_err(dai->dev, "Unsupported BCLK divider\n");
		return -EINVAL;
	}

	if (stream == SNDRV_PCM_STREAM_PLAYBACK) {
		regmap_update_bits(sai->regmap, SAI_CLK_DIV,
			SAI_CLK_DIV_TX_BCLKDIV_MASK, SAI_CLK_DIV_TX_BCLKDIV(bclk_div));
	} else {
		regmap_update_bits(sai->regmap, SAI_CLK_DIV,
			SAI_CLK_DIV_RX_BCLKDIV_MASK, SAI_CLK_DIV_RX_BCLKDIV(bclk_div));
	}
	/* Set mclk rate */
	mclk_div = aic_sai_get_mclk_div(sai, clk_rate, sai->mclk_freq);
	if (mclk_div < 0) {
		dev_err(dai->dev, "Unsupported MCLK divider\n");
		return -EINVAL;
	}

	regmap_update_bits(sai->regmap, SAI_CLK_DIV,
			SAI_CLK_DIV_MCLKDIV_MASK, SAI_CLK_DIV_MCLKDIV(mclk_div));
	return 0;
}

static int aic_sai_hw_params(struct snd_pcm_substream *substream,
		struct snd_pcm_hw_params *params, struct snd_soc_dai *dai)
{
	struct aic_sai *sai = snd_soc_dai_get_drvdata(dai);
	unsigned int word_size = params_width(params);
	unsigned int slot_width = params_physical_width(params);
	unsigned int slots = params_channels(params);
	int ret, sr, sw;
	u32 width;

	if (sai->slots)
		slots = sai->slots;

	if (sai->slot_width)
		slot_width = sai->slot_width;

	ret = aic_sai_set_chan_cfg(sai, substream->stream, params);
	if (ret < 0) {
		dev_err(dai->dev, "Invalid channel configuration\n");
		return ret;
	}

	switch (params_physical_width(params)) {
	case 8:
		width = DMA_SLAVE_BUSWIDTH_1_BYTE;
		break;
	case 16:
		width = DMA_SLAVE_BUSWIDTH_2_BYTES;
		break;
	case 32:
		width = DMA_SLAVE_BUSWIDTH_4_BYTES;
		break;
	default:
		dev_err(dai->dev, "Unsupported physical sample width: %d\n",
				params_physical_width(params));
		return -EINVAL;
	}

	sai->playback_dma_data.addr_width = width;
	sai->capture_dma_data.addr_width = width;

	/* Set LRCK_PERIOD */
	if (sai->bclk_ratio)
		aic_sai_set_lrck_period(sai, sai->bclk_ratio, substream->stream);
	else
		aic_sai_set_lrck_period(sai, slots * slot_width, substream->stream);

	/* Set sample resolution and slot width */
	sr = aic_sai_get_sr(sai, word_size);
	if (sr < 0)
		return -EINVAL;

	sw = aic_sai_get_sw(sai, slot_width);
	if (sw < 0)
		return -EINVAL;
	if (substream->stream == SNDRV_PCM_STREAM_PLAYBACK) {
		regmap_update_bits(sai->regmap, SAI_TX_FMT0,
			SAI_TX_FMT0_SW_MASK, SAI_TX_FMT0_SW(sw));
		regmap_update_bits(sai->regmap, SAI_TX_FMT0,
			SAI_TX_FMT0_SR_MASK, SAI_TX_FMT0_SR(sr));
	} else {
		regmap_update_bits(sai->regmap, SAI_RX_FMT0,
			SAI_RX_FMT0_SW_MASK, SAI_RX_FMT0_SW(sw));
		regmap_update_bits(sai->regmap, SAI_RX_FMT0,
			SAI_RX_FMT0_SR_MASK, SAI_RX_FMT0_SR(sr));
	}

	ret = aic_sai_set_clk(dai, params_rate(params), slots, slot_width, substream->stream);
	if (ret < 0) {
		dev_err(dai->dev, "aic set SAI clock error\n");
		return ret;
	}

	/* Flush FIFO before DMA starts to avoid discarding data */
	if (substream->stream == SNDRV_PCM_STREAM_PLAYBACK) {
		regmap_update_bits(sai->regmap, SAI_FIFO_CTL,
				SAI_FIFO_CTL_FTX(sai->sai_id),
				SAI_FIFO_CTL_FTX(sai->sai_id));
		regmap_write(sai->regmap, SAI_TX_CNT(sai->sai_id), 0);
	} else {
		regmap_update_bits(sai->regmap, SAI_FIFO_CTL,
				SAI_FIFO_CTL_FRX(sai->sai_id),
				SAI_FIFO_CTL_FRX(sai->sai_id));
		regmap_write(sai->regmap, SAI_RX_CNT(sai->sai_id), 0);
	}

	return 0;
}

static void aic_sai_start_capture(struct aic_sai *sai)
{
	/* FIFO flush done in hw_params, clear counter only */
	regmap_write(sai->regmap, SAI_RX_CNT(sai->sai_id), 0);
}

static void aic_sai_start_playback(struct aic_sai *sai)
{
	/* FIFO flush done in hw_params, clear counter only */
	regmap_write(sai->regmap, SAI_TX_CNT(sai->sai_id), 0);
	/* Enable DOUT */
	regmap_update_bits(sai->regmap, SAI_CTL,
			SAI_CTL_DOUT_EN(sai->sai_id), SAI_CTL_DOUT_EN(sai->sai_id));
}

static void aic_sai_stop_capture(struct aic_sai *sai)
{
	/* Flush RX FIFO and clear RX counter */
	regmap_update_bits(sai->regmap, SAI_FIFO_CTL,
			   SAI_FIFO_CTL_FRX(sai->sai_id),
			   SAI_FIFO_CTL_FRX(sai->sai_id));
	regmap_write(sai->regmap, SAI_RX_CNT(sai->sai_id), 0);
}

static void aic_sai_stop_playback(struct aic_sai *sai)
{
	/* Keep DOUT on while loopback is active */
	if (sai->loopback_channel)
		return;
	/* Disable DOUT */
	regmap_update_bits(sai->regmap, SAI_CTL, SAI_CTL_DOUT_EN(sai->sai_id), 0);
}

static int aic_sai_trigger(struct snd_pcm_substream *substream,
						int cmd, struct snd_soc_dai *dai)
{
	struct aic_sai *sai = snd_soc_dai_get_drvdata(dai);

	switch (cmd) {
	case SNDRV_PCM_TRIGGER_START:
	case SNDRV_PCM_TRIGGER_PAUSE_RELEASE:
	case SNDRV_PCM_TRIGGER_RESUME:
		if (substream->stream == SNDRV_PCM_STREAM_PLAYBACK)
			aic_sai_start_playback(sai);
		else
			aic_sai_start_capture(sai);
		break;
	case SNDRV_PCM_TRIGGER_STOP:
	case SNDRV_PCM_TRIGGER_PAUSE_PUSH:
	case SNDRV_PCM_TRIGGER_SUSPEND:
		if (substream->stream == SNDRV_PCM_STREAM_PLAYBACK)
			aic_sai_stop_playback(sai);
		else
			aic_sai_stop_capture(sai);
		break;
	default:
		return -EINVAL;
	}
	return 0;
}

static int aic_sai_startup(struct snd_pcm_substream *substream,
						struct snd_soc_dai *dai)
{
	int ret;

	/* Make sure that the period bytes are 8 bytes aligned according to
	 * the DMA transfer requested.
	 */
	ret = snd_pcm_hw_constraint_step(substream->runtime, 0,
					SNDRV_PCM_HW_PARAM_PERIOD_BYTES, 8);
	if (ret < 0) {
		dev_err(dai->dev, "Could not apply period step: %d\n", ret);
		return ret;
	}

	ret = snd_pcm_hw_constraint_step(substream->runtime, 0,
					SNDRV_PCM_HW_PARAM_BUFFER_BYTES, 8);
	if (ret < 0) {
		dev_err(dai->dev, "Could not apply buffer step: %d\n", ret);
		return ret;
	}

	return ret;
}

/* Per-instance loopback enum texts */
static const char *aic_sai_loopback_texts[AIC_SAI_MAX_CHANS][2];

static int aic_sai_loopback_info(struct snd_kcontrol *kcontrol,
				 struct snd_ctl_elem_info *uinfo)
{
	struct snd_soc_component *comp = snd_kcontrol_chip(kcontrol);
	struct aic_sai *sai = snd_soc_component_get_drvdata(comp);
	const char *texts[2] = { "Disabled", aic_sai_loopback_texts[sai->sai_id][1] };

	return snd_ctl_enum_info(uinfo, 1, 2, texts);
}

static int aic_sai_loopback_get(struct snd_kcontrol *kcontrol,
				struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *comp = snd_kcontrol_chip(kcontrol);
	struct aic_sai *sai = snd_soc_component_get_drvdata(comp);

	/* 0=Disabled, 1=DOUT(sai_id)->DIN(sai_id) */
	ucontrol->value.enumerated.item[0] = sai->loopback_channel ? 1 : 0;
	return 0;
}

static int aic_sai_loopback_put(struct snd_kcontrol *kcontrol,
				struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *comp = snd_kcontrol_chip(kcontrol);
	struct aic_sai *sai = snd_soc_component_get_drvdata(comp);
	unsigned int idx = ucontrol->value.enumerated.item[0];
	int hw_val, ch;

	if (idx > 1)
		return -EINVAL;

	/* hw_val: 0=Disabled, else sai_id+1 */
	hw_val = idx ? (sai->sai_id + 1) : 0;
	ch = idx ? sai->sai_id : -1;

	if (sai->loopback_channel == hw_val)
		return 0;

	sai->loopback_channel = hw_val;
	/* LOOP field: 0=normal, 1=CH0, 2=CH1, 3=CH2, 4=CH3 */
	regmap_update_bits(sai->regmap, SAI_CTL, SAI_CTL_LOOP_MASK,
			   hw_val ? (hw_val << 4) : 0);
	/* Loopback needs both TX and RX clock domains */
	if (ch >= 0) {
		regmap_update_bits(sai->regmap, SAI_CTL,
				   SAI_CTL_DOUT_EN(ch),
				   SAI_CTL_DOUT_EN(ch));
		/* Kick RX clock domain */
		regmap_update_bits(sai->regmap, SAI_FIFO_CTL,
				   SAI_FIFO_CTL_FRX(ch),
				   SAI_FIFO_CTL_FRX(ch));
		regmap_write(sai->regmap, SAI_RX_CNT(ch), 0);
	} else {
		regmap_update_bits(sai->regmap, SAI_CTL,
				   SAI_CTL_DOUT_EN_MASK, 0);
	}
	return 1;
}

static int aic_sai_dai_probe(struct snd_soc_dai *dai)
{
	struct aic_sai *sai = snd_soc_dai_get_drvdata(dai);
	struct snd_soc_component *comp = dai->component;
	struct snd_kcontrol_new lb_ctl = {
		.iface = SNDRV_CTL_ELEM_IFACE_MIXER,
		.info  = aic_sai_loopback_info,
		.get   = aic_sai_loopback_get,
		.put   = aic_sai_loopback_put,
	};
	int ret;

	snd_soc_dai_init_dma_data(dai, &sai->playback_dma_data, &sai->capture_dma_data);
	snd_soc_dai_set_drvdata(dai, sai);

	/* Register per-instance "Loopback N" control */
	lb_ctl.name = devm_kasprintf(comp->dev, GFP_KERNEL,
				     "Loopback %d", sai->sai_id);
	if (!lb_ctl.name)
		return -ENOMEM;

	ret = snd_soc_add_component_controls(comp, &lb_ctl, 1);
	if (ret)
		dev_warn(comp->dev, "Could not add Loopback control: %d\n", ret);

	return 0;
}

static const struct snd_soc_dai_ops aic_sai_dai_ops = {
	.probe = aic_sai_dai_probe,
	.startup = aic_sai_startup,
	.set_sysclk = aic_sai_set_sysclk,
	.set_bclk_ratio = aic_sai_set_bclk_ratio,
	.set_fmt = aic_sai_set_fmt,
	.set_tdm_slot = aic_sai_set_tdm_slot,
	.hw_params = aic_sai_hw_params,
	.trigger = aic_sai_trigger,
};

static struct snd_soc_dai_driver aic_sai_dai = {
	.capture = {
		.stream_name = "Capture",
		.channels_min = 1,
		.channels_max = 16,
		.rates = SNDRV_PCM_RATE_8000_384000,
		.formats = SNDRV_PCM_FMTBIT_U8 | SNDRV_PCM_FMTBIT_S16_LE | SNDRV_PCM_FMTBIT_S20_LE |
				SNDRV_PCM_FMTBIT_S24_LE | SNDRV_PCM_FMTBIT_S32_LE,
	},
	.playback = {
		.stream_name = "Playback",
		.channels_min = 1,
		.channels_max = 16,
		.rates = SNDRV_PCM_RATE_8000_384000,
		.formats = SNDRV_PCM_FMTBIT_U8 | SNDRV_PCM_FMTBIT_S16_LE | SNDRV_PCM_FMTBIT_S20_LE |
				SNDRV_PCM_FMTBIT_S24_LE | SNDRV_PCM_FMTBIT_S32_LE,
	},
	.ops = &aic_sai_dai_ops,
};


static const struct snd_soc_component_driver aic_sai_component = {
	.name = "aic_sai_comp",
	.legacy_dai_naming = 1,
};

static const struct snd_pcm_hardware aic_sai_pcm_hardware = {
	.info			= SNDRV_PCM_INFO_MMAP | SNDRV_PCM_INFO_MMAP_VALID |
					SNDRV_PCM_INFO_INTERLEAVED,
	.buffer_bytes_max	= 128 * 1024,
	.period_bytes_max	= 64 * 1024,
	.period_bytes_min	= 256,
	.periods_max		= 255,
	.periods_min		= 2,
	.fifo_size		= 0,
};

static const struct snd_dmaengine_pcm_config aic_sai_dmaengine_pcm_config = {
	.pcm_hardware = &aic_sai_pcm_hardware,
	.prepare_slave_config = snd_dmaengine_pcm_prepare_slave_config,
	.prealloc_buffer_size = 128 * 1024,
};

static bool aic_sai_rd_reg(struct device *dev, unsigned int reg)
{
	switch (reg) {
	case SAI_TXFIFO0:
	case SAI_TXFIFO1:
	case SAI_TXFIFO2:
	case SAI_TXFIFO3:
		return false;
	default:
		return true;
	}
}

static bool aic_sai_wr_reg(struct device *dev, unsigned int reg)
{
	switch (reg) {
	case SAI_RXFIFO0:
	case SAI_RXFIFO1:
	case SAI_RXFIFO2:
	case SAI_RXFIFO3:
	case SAI_TXFIFO_STS:
	case SAI_RXFIFO_STS:
		return false;
	default:
		return true;
	}
}

static bool aic_sai_volatile_reg(struct device *dev, unsigned int reg)
{
	switch (reg) {
	case SAI_CTL:
	case SAI_TX_FMT0:
	case SAI_TX_FMT1:
	case SAI_RX_FMT0:
	case SAI_RX_FMT1:
	case SAI_FIFO_CTL:
	case SAI_CLK_DIV:
	case SAI_CH_CFG:
	case SAI_TX0CH_SEL:
	case SAI_TX1CH_SEL:
	case SAI_TX2CH_SEL:
	case SAI_TX3CH_SEL:
	case SAI_TX0CH_MAP0:
	case SAI_TX0CH_MAP1:
	case SAI_TX1CH_MAP0:
	case SAI_TX1CH_MAP1:
	case SAI_TX2CH_MAP0:
	case SAI_TX2CH_MAP1:
	case SAI_TX3CH_MAP0:
	case SAI_TX3CH_MAP1:
	case SAI_RX0CH_SEL:
	case SAI_RX1CH_SEL:
	case SAI_RX2CH_SEL:
	case SAI_RX3CH_SEL:
	case SAI_RX0CH_MAP0:
	case SAI_RX0CH_MAP1:
	case SAI_RX1CH_MAP0:
	case SAI_RX1CH_MAP1:
	case SAI_RX2CH_MAP0:
	case SAI_RX2CH_MAP1:
	case SAI_RX3CH_MAP0:
	case SAI_RX3CH_MAP1:
	case SAI_TXFIFO0:
	case SAI_TXFIFO1:
	case SAI_TXFIFO2:
	case SAI_TXFIFO3:
	case SAI_RXFIFO0:
	case SAI_RXFIFO1:
	case SAI_RXFIFO2:
	case SAI_RXFIFO3:
	case SAI_INT_STS:
	case SAI_TX0_CNT:
	case SAI_TX1_CNT:
	case SAI_TX2_CNT:
	case SAI_TX3_CNT:
	case SAI_RX0_CNT:
	case SAI_RX1_CNT:
	case SAI_RX2_CNT:
	case SAI_RX3_CNT:
		return true;
	default:
		return false;
	}
}

static const struct reg_default aic_sai_reg_default[] = {
	{ SAI_CTL, 0xc000c000 },
	{ SAI_TX_FMT0, 0x00000033 },
	{ SAI_TX_FMT1, 0x00000030 },
	{ SAI_RX_FMT0, 0x00000033 },
	{ SAI_RX_FMT1, 0x00000030 },
	{ SAI_INT_STS, 0x11110000 },
	{ SAI_INT_EN, 0x00000000 },
	{ SAI_FIFO_CTL, 0x000200f0 },
	{ SAI_CLK_DIV, 0x00000000 },
	{ SAI_CH_CFG, 0x00000000 },
	{ SAI_TX0CH_SEL, 0x00000000 },
	{ SAI_TX1CH_SEL, 0x00000000 },
	{ SAI_TX2CH_SEL, 0x00000000 },
	{ SAI_TX3CH_SEL, 0x00000000 },
	{ SAI_TX0CH_MAP0, 0x00000000 },
	{ SAI_TX0CH_MAP1, 0x00000000 },
	{ SAI_TX1CH_MAP0, 0x00000000 },
	{ SAI_TX1CH_MAP1, 0x00000000 },
	{ SAI_TX2CH_MAP0, 0x00000000 },
	{ SAI_TX2CH_MAP1, 0x00000000 },
	{ SAI_TX3CH_MAP0, 0x00000000 },
	{ SAI_TX3CH_MAP1, 0x00000000 },
	{ SAI_RX0CH_SEL, 0x00000000 },
	{ SAI_RX1CH_SEL, 0x00000000 },
	{ SAI_RX2CH_SEL, 0x00000000 },
	{ SAI_RX3CH_SEL, 0x00000000 },
	{ SAI_RX0CH_MAP0, 0x00000000 },
	{ SAI_RX0CH_MAP1, 0x00000000 },
	{ SAI_RX1CH_MAP0, 0x00000000 },
	{ SAI_RX1CH_MAP1, 0x00000000 },
	{ SAI_RX2CH_MAP0, 0x00000000 },
	{ SAI_RX2CH_MAP1, 0x00000000 },
	{ SAI_RX3CH_MAP0, 0x00000000 },
	{ SAI_RX3CH_MAP1, 0x00000000 },
	{ SAI_VERSION, 0x00000100 },
};

static const struct regmap_config aic_sai_regmap_config = {
	.reg_bits = 32,
	.reg_stride = 4,
	.val_bits = 32,
	.max_register = SAI_VERSION,
	.cache_type = REGCACHE_FLAT,
	.reg_defaults = aic_sai_reg_default,
	.num_reg_defaults = ARRAY_SIZE(aic_sai_reg_default),
	.writeable_reg = aic_sai_wr_reg,
	.readable_reg = aic_sai_rd_reg,
	.volatile_reg = aic_sai_volatile_reg,
};

static void aic_sai_enable_drq(struct aic_sai *sai)
{
	/* Enable TX0 DRQ */
	regmap_update_bits(sai->regmap, SAI_INT_EN,
			SAI_INT_EN_TX_DRQ(0), SAI_INT_EN_TX_DRQ(0));
	/* Enable TX1 DRQ */
	regmap_update_bits(sai->regmap, SAI_INT_EN,
			SAI_INT_EN_TX_DRQ(1), SAI_INT_EN_TX_DRQ(1));
	/* Enable TX2 DRQ */
	regmap_update_bits(sai->regmap, SAI_INT_EN,
			SAI_INT_EN_TX_DRQ(2), SAI_INT_EN_TX_DRQ(2));
	/* Enable TX3 DRQ */
	regmap_update_bits(sai->regmap, SAI_INT_EN,
			SAI_INT_EN_TX_DRQ(3), SAI_INT_EN_TX_DRQ(3));
	/* Enable RX0 DRQ */
	regmap_update_bits(sai->regmap, SAI_INT_EN,
			SAI_INT_EN_RX_DRQ(0), SAI_INT_EN_RX_DRQ(0));
	/* Enable RX1 DRQ */
	regmap_update_bits(sai->regmap, SAI_INT_EN,
			SAI_INT_EN_RX_DRQ(1), SAI_INT_EN_RX_DRQ(1));
	/* Enable RX2 DRQ */
	regmap_update_bits(sai->regmap, SAI_INT_EN,
			SAI_INT_EN_RX_DRQ(2), SAI_INT_EN_RX_DRQ(2));
	/* Enable RX3 DRQ */
	regmap_update_bits(sai->regmap, SAI_INT_EN,
			SAI_INT_EN_RX_DRQ(3), SAI_INT_EN_RX_DRQ(3));
}

static int aic_sai_runtime_resume(struct device *dev)
{
	struct aic_sai *sai = dev_get_drvdata(dev);
	int ret;

	ret = clk_prepare_enable(sai->clk);
	if (ret) {
		dev_err(dev, "Failed to enable SAI clock");
		return ret;
	}

	/* Enable the whole hardware block */
	regmap_update_bits(sai->regmap, SAI_CTL, SAI_CTL_GEN, SAI_CTL_GEN);
	return 0;
}

static int aic_sai_runtime_suspend(struct device *dev)
{
	struct aic_sai *sai = dev_get_drvdata(dev);

	/* Disable the whole hardware block */
	regmap_update_bits(sai->regmap, SAI_CTL, SAI_CTL_GEN, 0);
	regmap_update_bits(sai->regmap, SAI_CTL, SAI_CTL_TXEN, 0);
	regmap_update_bits(sai->regmap, SAI_CTL, SAI_CTL_RXEN, 0);

	regcache_cache_only(sai->regmap, true);
	clk_disable_unprepare(sai->clk);
	return 0;
}

static int aic_sai_resume(struct device *dev)
{
	struct aic_sai *sai = dev_get_drvdata(dev);
	int ret;

	ret = clk_set_rate(sai->clk, SAI_DEFAULT_CLK_RATE);
	if (ret) {
		dev_err(dev, "Failed to set SAI clock");
		return ret;
	}

	ret = clk_prepare_enable(sai->clk);
	if (ret) {
		dev_err(dev, "Failed to enable SAI clock");
		return ret;
	}

	ret = reset_control_deassert(sai->rst);
	if (ret) {
		dev_err(dev, "Failed to enable SAI rst");
		goto err_disable_clk;
	}
	regcache_cache_only(sai->regmap, false);
	regcache_mark_dirty(sai->regmap);

	ret = regcache_sync(sai->regmap);
	if (ret) {
		dev_err(dev, "Failed to sync regmap cache\n");
		goto err_disable_clk;
	}

	/* Enable MCLK OUT enable */
	regmap_update_bits(sai->regmap, SAI_CLK_DIV,
					SAI_CLK_DIV_MCLKO_EN, SAI_CLK_DIV_MCLKO_EN);
	/* Configure valid data to occupy the low bytes of TX FIFO */
	regmap_update_bits(sai->regmap, SAI_FIFO_CTL,
					SAI_FIFO_CTL_TXIM, SAI_FIFO_CTL_TXIM);
	/* Configure valid data to occupy the low bytes of RX FIFO */
	regmap_update_bits(sai->regmap, SAI_FIFO_CTL,
					SAI_FIFO_CTL_RXOM_MASK, SAI_FIFO_CTL_RXOM(1));

	/* Enable the whole hardware block */
	regmap_update_bits(sai->regmap, SAI_CTL, SAI_CTL_GEN, SAI_CTL_GEN);
	regmap_update_bits(sai->regmap, SAI_CTL, SAI_CTL_TXEN, SAI_CTL_TXEN);
	regmap_update_bits(sai->regmap, SAI_CTL, SAI_CTL_RXEN, SAI_CTL_RXEN);
	/* SET I2S MODE */
	regmap_update_bits(sai->regmap, SAI_CTL, SAI_CTL_TX_MODE_SEL_MASK, SAI_CTL_TX_LEFT_MODE);
	regmap_update_bits(sai->regmap, SAI_CTL, SAI_CTL_RX_MODE_SEL_MASK, SAI_CTL_RX_LEFT_MODE);
	/* Enable whole DRQ */
	aic_sai_enable_drq(sai);

	return 0;

err_disable_clk:
	reset_control_assert(sai->rst);
	clk_disable_unprepare(sai->clk);
	return ret;
}

static int aic_sai_suspend(struct device *dev)
{
	struct aic_sai *sai = dev_get_drvdata(dev);

	/* Disable the whole hardware block */
	regmap_update_bits(sai->regmap, SAI_CTL, SAI_CTL_GEN, 0);
	regmap_update_bits(sai->regmap, SAI_CTL, SAI_CTL_TXEN, 0);
	regmap_update_bits(sai->regmap, SAI_CTL, SAI_CTL_RXEN, 0);

	regcache_cache_only(sai->regmap, true);
	reset_control_assert(sai->rst);
	clk_disable_unprepare(sai->clk);
	return 0;
}

static int aic_sai_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = dev->of_node;
	const char *node_name = np->name;
	struct aic_sai *sai;
	struct resource *res;
	void __iomem *regs;
	int ret;

	sai = devm_kzalloc(&pdev->dev, sizeof(*sai), GFP_KERNEL);
	if (!sai)
		return -ENOMEM;
	platform_set_drvdata(pdev, sai);
	sai->mclk_freq = SAI_DEFAULT_CLK_RATE;

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!res) {
		dev_err(&pdev->dev, "No memory resource\n");
		return -ENODEV;
	}
	/* SAI instances share one register block */
	regs = devm_ioremap(&pdev->dev, res->start, resource_size(res));
	if (!regs) {
		dev_err(&pdev->dev, "ioremap failed\n");
		return -ENOMEM;
	}

	sai->regmap = devm_regmap_init_mmio(&pdev->dev, regs,
						&aic_sai_regmap_config);
	if (IS_ERR(sai->regmap)) {
		dev_err(&pdev->dev, "Regmap initialization failed\n");
		return PTR_ERR(sai->regmap);
	}

	/* Get SAI Clock Structure */
	sai->clk = devm_clk_get(&pdev->dev, NULL);
	if (IS_ERR(sai->clk)) {
		dev_err(&pdev->dev, "Can not get SAI module clock\n");
		return PTR_ERR(sai->clk);
	}

	ret = clk_prepare_enable(sai->clk);
	if (ret) {
		dev_err(&pdev->dev, "Failed to enable SAI clock");
		return ret;
	}

	/* Set module clock rate */
	ret = clk_set_rate(sai->clk, SAI_DEFAULT_CLK_RATE);
	if (ret) {
		dev_err(&pdev->dev, "Failed to set SAI clock rate\n");
		clk_disable_unprepare(sai->clk);
		return ret;
	}

	/* Get SAI Reset Control */
	sai->rst = devm_reset_control_get_shared(&pdev->dev, NULL);
	if (IS_ERR(sai->rst)) {
		dev_err(&pdev->dev, "Failed to get SAI reset control\n");
		goto err_suspend;
	}

	ret = reset_control_deassert(sai->rst);
	if (ret) {
		dev_err(&pdev->dev, "Failed to deassert SAI reset control\n");
		goto err_suspend;
	}

	/* Enable MCLK OUT enable */
	regmap_update_bits(sai->regmap, SAI_CLK_DIV,
					SAI_CLK_DIV_MCLKO_EN, SAI_CLK_DIV_MCLKO_EN);
	/* Configure valid data to occupy the low bytes of TX FIFO */
	regmap_update_bits(sai->regmap, SAI_FIFO_CTL,
					SAI_FIFO_CTL_TXIM, SAI_FIFO_CTL_TXIM);
	/* Configure valid data to occupy the low bytes of RX FIFO */
	regmap_update_bits(sai->regmap, SAI_FIFO_CTL,
					SAI_FIFO_CTL_RXOM_MASK, SAI_FIFO_CTL_RXOM(1));

	if (strncmp(node_name, "sai0", 4) == 0)
		sai->sai_id = 0;
	else if (strncmp(node_name, "sai1", 4) == 0)
		sai->sai_id = 1;
	else if (strncmp(node_name, "sai2", 4) == 0)
		sai->sai_id = 2;
	else if (strncmp(node_name, "sai3", 4) == 0)
		sai->sai_id = 3;
	else {
		dev_err(&pdev->dev, "unable to obtain node name correctly\n");
		ret = -EINVAL;
		reset_control_assert(sai->rst);
		clk_disable_unprepare(sai->clk);
		return ret;
	}

	sai->playback_dma_data.addr = res->start + SAI_TXFIFO(sai->sai_id);
	sai->playback_dma_data.maxburst = 1;
	sai->capture_dma_data.addr = res->start + SAI_RXFIFO(sai->sai_id);
	sai->capture_dma_data.maxburst = 1;

	/* Enable GEN TXEN and RXEN */
	regmap_update_bits(sai->regmap, SAI_CTL, SAI_CTL_GEN, SAI_CTL_GEN);
	regmap_update_bits(sai->regmap, SAI_CTL, SAI_CTL_TXEN, SAI_CTL_TXEN);
	regmap_update_bits(sai->regmap, SAI_CTL, SAI_CTL_RXEN, SAI_CTL_RXEN);

	regmap_update_bits(sai->regmap, SAI_CTL, SAI_CTL_TX_MODE_SEL_MASK, SAI_CTL_TX_LEFT_MODE);
	regmap_update_bits(sai->regmap, SAI_CTL, SAI_CTL_RX_MODE_SEL_MASK, SAI_CTL_RX_LEFT_MODE);

	aic_sai_enable_drq(sai);

	clk_disable_unprepare(sai->clk);

	pm_runtime_set_active(&pdev->dev);
	// disable pmruntime
	// pm_runtime_enable(&pdev->dev);
	if (!pm_runtime_enabled(&pdev->dev)) {
		ret = aic_sai_runtime_resume(&pdev->dev);
		if (ret)
			goto err_pm_disable;
	}

	ret = devm_snd_dmaengine_pcm_register(&pdev->dev,
						&aic_sai_dmaengine_pcm_config, 0);
	if (ret) {
		dev_err(&pdev->dev, "Could not register PCM DMA\n");
		goto err_pm_disable;
	}

	ret = devm_snd_soc_register_component(&pdev->dev,
						&aic_sai_component,
						&aic_sai_dai, 1);
	if (ret) {
		dev_err(&pdev->dev, "Could not register CPU DAI\n");
		goto err_pm_disable;
	}

	/* Prepare per-instance loopback enum texts */
	aic_sai_loopback_texts[sai->sai_id][0] = "Disabled";
	aic_sai_loopback_texts[sai->sai_id][1] =
		devm_kasprintf(&pdev->dev, GFP_KERNEL,
			       "DOUT%d->DIN%d", sai->sai_id, sai->sai_id);
	if (!aic_sai_loopback_texts[sai->sai_id][1]) {
		ret = -ENOMEM;
		goto err_pm_disable;
	}

	return 0;

err_pm_disable:
	pm_runtime_disable(&pdev->dev);
err_suspend:
	clk_disable_unprepare(sai->clk);

	if (!IS_ERR(sai->rst))
		reset_control_assert(sai->rst);

	return ret;
}

static int aic_sai_remove(struct platform_device *pdev)
{
	struct aic_sai *sai = dev_get_drvdata(&pdev->dev);

	pm_runtime_disable(&pdev->dev);
	if (!pm_runtime_status_suspended(&pdev->dev))
		aic_sai_runtime_suspend(&pdev->dev);

	if (!IS_ERR(sai->rst))
		reset_control_assert(sai->rst);

	return 0;
}

static const struct of_device_id aic_sai_match[] = {
	{
		.compatible = "artinchip,aic-sai-v1.0",
	},
	{}
};

MODULE_DEVICE_TABLE(of, aic_sai_match);

static const struct dev_pm_ops aic_sai_pm_ops = {
	SET_RUNTIME_PM_OPS(aic_sai_runtime_suspend, aic_sai_runtime_resume, NULL)
	SET_SYSTEM_SLEEP_PM_OPS(aic_sai_suspend, aic_sai_resume)
};

static struct platform_driver aic_sai_driver = {
	.probe = aic_sai_probe,
	.remove = aic_sai_remove,
	.driver = {
		.name = "aic-sai",
		.of_match_table = aic_sai_match,
		.pm = &aic_sai_pm_ops,
	}
};

module_platform_driver(aic_sai_driver);
MODULE_AUTHOR("hjh <jiehua.huang@artinchip.com>");
MODULE_DESCRIPTION("ArtInChip aic SAI driver");
MODULE_LICENSE("GPL");
