// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * CANFD driver of ArtInChip SoC
 *
 * Copyright (C) 2024-2025 ArtInChip Technology Co., Ltd.
 * Authors:  Siyao Li <siyao.li@artinchip.com>
 */
#include <linux/netdevice.h>
#include <linux/can.h>
#include <linux/can/dev.h>
#include <linux/can/error.h>
#include <linux/clk.h>
#include <linux/reset.h>
#include <linux/delay.h>
#include <linux/interrupt.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/platform_device.h>
#include <linux/dmaengine.h>
#include <linux/dma-mapping.h>

#define AIC_CANFD_NAME "aic-canfd"

/* Register address */
#define CANFD_RBUF0_REG				0x0000
#define CANFD_RBUF1_REG				0x0004
#define CANFD_TBUF0_REG				0x0050
#define CANFD_TBUF1_REG				0x0054
#define CANFD_CFG_STAT_REG			0x00A0
#define CANFD_TCMD_REG				0x00A1
#define CANFD_TCTRL_REG				0x00A2
#define CANFD_RCTRL_REG				0x00A3
#define CANFD_RTIE_REG				0x00A4
#define CANFD_RTIF_REG				0x00A5
#define CANFD_ERRINT_REG			0x00A6
#define CANFD_LIMIT_REG				0x00A7
#define CANFD_SSEG1_REG				0x00A8
#define CANFD_SSEG2_REG				0x00A9
#define CANFD_SSJW_REG				0x00AA
#define CANFD_SPRESC_REG			0x00AB
#define CANFD_FSEG1_REG				0x00AC
#define CANFD_FSEG2_REG				0x00AD
#define CANFD_FSJW_REG				0x00AE
#define CANFD_FPRESC_REG			0x00AF
#define CANFD_EALCAP_REG			0x00B0
#define CANFD_TDC_REG				0x00B1
#define CANFD_RECNT_REG				0x00B2
#define CANFD_TECNT_REG				0x00B3
#define CANFD_ACFCTRL_REG			0x00B4
#define CANFD_TIMECFG_REG			0x00B5
#define CANFD_EN0_REG				0x00B6
#define CANFD_EN1_REG				0x00B7
#define CANFD_ACODEx_REG			0x00B8
#define CANFD_TBSLOT_REG			0x00BE
#define CANFD_TTCFG_REG				0x00BF
#define CANFD_DMAC_REG				0x00D4

/* Status reg */
#define CANFD_CFG_RESET_FLAG			BIT(7)
#define CANFD_CFG_RESET_SHIFT			7
#define CANFD_CFG_LBME_FLAG			BIT(6)
#define CANFD_CFG_LBMI_FLAG			BIT(5)
#define CANFD_CFG_TPSS_FLAG			BIT(4)
#define CANFD_CFG_TSSS_FLAG			BIT(3)
#define CANFD_CFG_RACTIVE_FLAG			BIT(2)
#define CANFD_CFG_TACTIVE_FLAG			BIT(1)
#define CANFD_CFG_BUSOFF_FLAG			BIT(0)

#define CANFD_TCMD_TBSEL_FLAG			BIT(7)
#define CANFD_TCMD_LOM_FLAG			BIT(6)
#define CANFD_TCMD_STBY_FLAG			BIT(5)
#define CANFD_TCMD_TPE_FLAG			BIT(4)
#define CANFD_TCMD_TPA_FLAG			BIT(3)
#define CANFD_TCMD_TSONE_FLAG			BIT(2)
#define CANFD_TCMD_TSALL_FLAG			BIT(1)
#define CANFD_TCMD_TSA_FLAG			BIT(0)

/* arb lost reg */
#define CANFD_EALCAP_ALC_MASK		GENMASK(4, 0)
#define CANFD_EALCAP_ALC_ID28		0x00
#define CANFD_EALCAP_ALC_ID27		0x01
#define CANFD_EALCAP_ALC_ID26		0x02
#define CANFD_EALCAP_ALC_ID25		0x03
#define CANFD_EALCAP_ALC_ID24		0x04
#define CANFD_EALCAP_ALC_ID23		0x05
#define CANFD_EALCAP_ALC_ID22		0x06
#define CANFD_EALCAP_ALC_ID21		0x07
#define CANFD_EALCAP_ALC_ID20		0x08
#define CANFD_EALCAP_ALC_ID19		0x09
#define CANFD_EALCAP_ALC_ID18		0x0A
#define CANFD_EALCAP_ALC_SRTR		0x0B
#define CANFD_EALCAP_ALC_IDE		0x0C
#define CANFD_EALCAP_ALC_ID17		0x0D
#define CANFD_EALCAP_ALC_ID16		0x0E
#define CANFD_EALCAP_ALC_ID15		0x0F
#define CANFD_EALCAP_ALC_ID14		0x10
#define CANFD_EALCAP_ALC_ID13		0x11
#define CANFD_EALCAP_ALC_ID12		0x12
#define CANFD_EALCAP_ALC_ID11		0x13
#define CANFD_EALCAP_ALC_ID10		0x14
#define CANFD_EALCAP_ALC_ID9		0x15
#define CANFD_EALCAP_ALC_ID8		0x16
#define CANFD_EALCAP_ALC_ID7		0x17
#define CANFD_EALCAP_ALC_ID6		0x18
#define CANFD_EALCAP_ALC_ID5		0x19
#define CANFD_EALCAP_ALC_ID4		0x1A
#define CANFD_EALCAP_ALC_ID3		0x1B
#define CANFD_EALCAP_ALC_ID2		0x1C
#define CANFD_EALCAP_ALC_ID1		0x1D
#define CANFD_EALCAP_ALC_ID0		0x1E
#define CANFD_EALCAP_ALC_RTR		0x1F

/* Kind of error*/
#define CANFD_EALCAP_KOER_SHIFT         5
#define CANFD_EALCAP_KOER_MASK          GENMASK(7, CANFD_EALCAP_KOER_SHIFT)
#define CANFD_EALCAP_KOER_NO            (0x0 << CANFD_EALCAP_KOER_SHIFT)
#define CANFD_EALCAP_KOER_BIT           (0x1 << CANFD_EALCAP_KOER_SHIFT)
#define CANFD_EALCAP_KOER_FORMAT        (0x2 << CANFD_EALCAP_KOER_SHIFT)
#define CANFD_EALCAP_KOER_STUFF         (0x3 << CANFD_EALCAP_KOER_SHIFT)
#define CANFD_EALCAP_KOER_ACK           (0x4 << CANFD_EALCAP_KOER_SHIFT)
#define CANFD_EALCAP_KOER_CRC           (0x5 << CANFD_EALCAP_KOER_SHIFT)
#define CANFD_EALCAP_KOER_OTHER         (0x6 << CANFD_EALCAP_KOER_SHIFT)
#define CANFD_EALCAP_KOER_NO_USE        (0x7 << CANFD_EALCAP_KOER_SHIFT)
#define CANFD_EALCAP_ALC_MASK           GENMASK(4, 0)

/* Recv buf0 reg */
#define CANFD_RBUF0_ESI_SHIFT			31
#define CANFD_RBUF0_ID_EXT_MASK			GENMASK(28, 0)
#define CANFD_RBUF0_ID_STAND_MASK		GENMASK(10, 0)

/* Recv buf1 reg */
#define CANFD_RBUF1_CYCLE_TIME			GENMASK(31, 16)
#define CANFD_RBUF1_KOER_MASK			GENMASK(15, 13)
#define CANFD_RBUF1_TX_SHIFT			12
#define CANFD_RBUF1_IDE_SHIFT			7
#define CANFD_RBUF1_RTR_SHIFT			6
#define CANFD_RBUF1_FDF_SHIFT			5
#define CANFD_RBUF1_BRS_SHIFT			4
#define CANFD_RBUF1_IDE_FLAG			BIT(7)
#define CANFD_RBUF1_RTR_FLAG			BIT(6)
#define CANFD_RBUF1_FDF_FLAG			BIT(5)
#define CANFD_RBUF1_BRS_FLAG			BIT(4)
#define CANFD_RBUF1_DLC_MASK			GENMASK(3, 0)

/* Send buf01 reg */
#define CANFD_TBUF0_ESI_SHIFT			31
#define CANFD_TBUF0_ID_STAND_MASK		GENMASK(28, 0)
#define CANFD_TBUF0_ID_EXT_MASK			GENMASK(10, 0)

/* Send buf1 reg */
#define CANFD_TBUF1_IDE_FLAG			BIT(7)
#define CANFD_TBUF1_RTR_FLAG			BIT(6)
#define CANFD_TBUF1_FDF_FLAG			BIT(5)
#define CANFD_TBUF1_BRS_FLAG			BIT(4)
#define CANFD_TBUF1_IDE_SHIFT			7
#define CANFD_TBUF1_RTR_SHIFT			6
#define CANFD_TBUF1_FDF_SHIFT			5
#define CANFD_TBUF1_BRS_SHIFT			4

#define CANFD_TCTRL_FD_ISO_FLAG			BIT(7)
#define CANFD_TCTRL_TSNEXT_FLAG			BIT(6)
#define CANFD_TCTRL_TSMODE_FLAG			BIT(5)
#define CANFD_TCTRL_TTTBM_FLAG			BIT(4)
#define CANFD_TCTRL_TSSTAT_MASK			GENMASK(1, 0)

#define CANFD_RCTRL_SACK_FLAG			BIT(7)
#define CANFD_RCTRL_SACK_SHIFT			7
#define CANFD_RCTRL_ROM_SHIFT			6
#define CANFD_RCTRL_ROV_SHIFT			5
#define CANFD_RCTRL_RREL_FLAG			BIT(4)
#define CANFD_RCTRL_RBALL_SHIFT			3
#define CANFD_RCTRL_RSTAT_MASK			GENMASK(1, 0)

#define CANFD_RTIE_ALL_MASK			GENMASK(7, 0)
#define CANFD_RBUF_DATA(n)			(((n) & 0x1) << 12)

#define CANFD_RTIF_RIF_FLAG			BIT(7)
#define CANFD_RTIF_ROIF_FLAG			BIT(6)
#define CANFD_RTIF_RFIF_FLAG			BIT(5)
#define CANFD_RTIF_RAFIF_FLAG			BIT(4)
#define CANFD_RTIF_TPIF_FLAG			BIT(3)
#define CANFD_RTIF_TSIF_FLAG			BIT(2)
#define CANFD_RTIF_EIF_FLAG			BIT(1)
#define CANFD_RTIF_AIF_FLAG			BIT(0)

#define CANFD_ERRINT_EWARN_FLAG			BIT(7)
#define CANFD_ERRINT_EPASS_FLAG			BIT(6)
#define CANFD_ERRINT_EPIE_FLAG			BIT(5)
#define CANFD_ERRINT_EPIF_FLAG			BIT(4)
#define CANFD_ERRINT_ALIE_FLAG			BIT(3)
#define CANFD_ERRINT_ALIF_FLAG			BIT(2)
#define CANFD_ERRINT_BEIE_FLAG			BIT(1)
#define CANFD_ERRINT_BEIF_FLAG			BIT(0)

#define CANFD_LIMIT_AFWL_MASK			GENMASK(7, 4)
#define CANFD_LIMIT_EWL_MASK			GENMASK(3, 0)

#define CANFD_TTCFG_WTIE_FLAG			BIT(7)
#define CANFD_TTCFG_WTIF_FLAG			BIT(6)
#define CANFD_TTCFG_TEIF_FLAG			BIT(5)
#define CANFD_TTCFG_TTIE_FLAG			BIT(4)
#define CANFD_TTCFG_TTIF_FLAG			BIT(3)
#define CANFD_TTCFG_T_PRESC_MASK		GENMASK(2, 1)
#define CANFD_TTCFG_TTEN_FLAG			BIT(0)

#define CANFD_SCR_THR_SHIFT			24
#define CANFD_SCR_EN_SHIFT			16
#define CANFD_SCR_EN_FLAG			BIT(0)

#define CANFD_DST_EN_SHIFT			8
#define CANFD_DMAC_DST_EN_FLAG			BIT(0)
#define CANFD_DMAC_TS_AUTO_FLAG			BIT(1)

#define CANFD_SEG_1_SHIFT			0
#define CANFD_SEG_2_SHIFT			8
#define CANFD_SJW_SHIFT				16
#define CANFD_PRESC_SHIFT			24

#define CANFD_FRAME_LENGHT_MAX			64
#define CANFD_FRAME_HEAD_BYTES_LEN		8

enum canfd_tx_mode_t {
	CANFD_TXMODE_FULL     = 0,
	CANFD_TXMODE_STB_FIFO = 1,
	CANFD_TXMODE_STB_PRIO = 2,
	CANFD_TXMODE_PTB = 3
};

enum canfd_tx_type_t {
	CANFD_TXTYPE_TSONE = 0,
	CANFD_TXTYPE_TSALL = 1,
	CANFD_TXTYPE_TTCAN = 2
};

enum canfd_filter_sel_t {
	CANFD_FILTER_CODE = 0,
	CANFD_FILTER_MASK = 1
};

enum canfd_run_mode_t {
	CANFD_RUNMODE_NORMAL   = 0,
	CANFD_RUNMODE_EXTERNAL = 1,
	CANFD_RUNMODE_INTERNAL = 2
};

enum canfd_tbsel_t {
	CANFD_TB_TYPE_PTB   = 0,
	CANFD_TB_TYPE_STB = 1
};

enum canfd_reset_stat_t {
	CANFD_NO_RESET = 0,
	CANFD_ACT_RESET = 1
};

enum frame_type_t {
	CAN_MASK = 0,
	CANFD_MASK = 1
};

enum canfd_mode_flag_t {
	CANFD_MODE_CPU = 0,
	CANFD_MODE_DMA = 1
};

struct aic_canfd_dma {
	struct dma_chan		*chan_tx;
	struct dma_chan		*chan_rx;
	u32			*tx_buf;
	u32			*rx_buf;
	struct completion	cmd_complete;
	dma_addr_t		dma_buf;
	dma_addr_t		rx_dma_buf;
	dma_addr_t		tx_dma_buf;
	unsigned int		dma_len;
	bool			chan_flag;
	enum dma_transfer_direction dma_transfer_dir;
	enum dma_data_direction dma_data_dir;
};

struct aic_priv {
	struct can_priv can;
	struct device *dev;
	struct platform_device *pdev;
	void __iomem *base;
	bool available;
	struct clk *clk;
	struct reset_control *rst;
	int tx_mode;
	int tx_type;
	int run_mode;
	unsigned int tbsel; /*tbsel=0 choose PTB,tbsel=1 choose STB*/
	/* lock for concurrent mcr register writes */
	spinlock_t cmdreg_lock;
	struct aic_canfd_dma *dma;
	int dma_mode_flag;
	struct resource *mem_res;
};

static const struct can_bittiming_const aic_can_bittiming_const = {
	.name = AIC_CANFD_NAME,
	.tseg1_min = 2,
	.tseg1_max = 65,
	.tseg2_min = 1,
	.tseg2_max = 16,
	.sjw_max = 8,
	.brp_min = 1,
	.brp_max = 512,
	.brp_inc = 1,
};

static const struct can_bittiming_const aic_can_data_bittiming_const = {
	.name = AIC_CANFD_NAME,
	.tseg1_min = 2,
	.tseg1_max = 17,
	.tseg2_min = 1,
	.tseg2_max = 8,
	.sjw_max = 16,
	.brp_min = 1,
	.brp_max = 512,
	.brp_inc = 1,
};

static void canfd_reg_enable(void __iomem *base, int offset, int bit)
{
	int tmp = readb(base + offset);

	tmp |= bit;
	writeb(tmp, base + offset);
}

static void canfd_reg_disable(void __iomem *base, int offset, int bit)
{
	int tmp = readb(base + offset);

	tmp &= ~bit;
	writeb(tmp, base + offset);
}

static void canfd_clr_irq_flag(void __iomem *base, int offset, int bit)
{
	int tmp = readb(base + offset);

	tmp |= bit;
	writeb(tmp, base + offset);
}

static void set_reset_mode(struct net_device *dev, u8 reset)
{
	struct aic_priv *priv = netdev_priv(dev);
	u32 val = 0;
	int ret;
	void __iomem *base = priv->base;

	val = readb(base + CANFD_CFG_STAT_REG);

	if (reset && (val & CANFD_CFG_RESET_FLAG))
		return;

	val &= ~CANFD_CFG_RESET_FLAG;
	val |= (reset << CANFD_CFG_RESET_SHIFT);
	writeb(val, base + CANFD_CFG_STAT_REG);

	ret = val & CANFD_CFG_RESET_FLAG;
	while ((readb(base + CANFD_CFG_STAT_REG) & CANFD_CFG_RESET_FLAG) != ret) {
		continue;
	};
}

void aic_canfd_set_dma_request(struct aic_priv *priv, u32 frame_data_len)
{
	u32 val = 0;

	val |= CANFD_DMAC_DST_EN_FLAG;
	val |= (frame_data_len + CANFD_FRAME_HEAD_BYTES_LEN) << CANFD_DST_EN_SHIFT;
	val |= CANFD_SCR_EN_FLAG << CANFD_SCR_EN_SHIFT;
	val |= (frame_data_len + CANFD_FRAME_HEAD_BYTES_LEN) << CANFD_SCR_THR_SHIFT;

	writel(val, priv->base + CANFD_DMAC_REG);
}

/* Configure CANFD bittiming, this function is called in reset mode only */
static int aic_canfd_set_bittiming(struct net_device *dev)
{
	struct aic_priv *priv = netdev_priv(dev);
	struct can_bittiming *bt = &priv->can.bittiming;
	struct can_bittiming *dbt = &priv->can.data_bittiming;

	int ret;
	u32 reset_mode, bittiming_temp, data_bittiming_temp;

	reset_mode = readb(priv->base + CANFD_CFG_STAT_REG);
	if ((reset_mode & CANFD_CFG_RESET_FLAG) == 0) {
		netdev_alert(dev, "Not in reset mode, cannot set bit timing\n");
		return -EPERM;
	}

	/*The input bittime setting is incorrect, should be correct*/
	ret = (((int)(bt->phase_seg1) - 2) < 0) || (((int)bt->phase_seg2 - 1) < 0) ||
	      (((int)(bt->sjw) - 1) < 0) || (((int)(bt->brp) - 1) < 0);
	if (ret) {
		netdev_err(dev, "slow bittime configuration is incorrect\n");
		return -EINVAL;
	}

	bittiming_temp = ((bt->phase_seg1 - 2) << CANFD_SEG_1_SHIFT) |
			 ((bt->phase_seg2 - 1) << CANFD_SEG_2_SHIFT) |
			 ((bt->sjw - 1) << CANFD_SJW_SHIFT) |
			 ((bt->brp - 1) << CANFD_PRESC_SHIFT);
	writel(bittiming_temp, priv->base + CANFD_SSEG1_REG);

	ret = (((int)(dbt->phase_seg1) - 2) < 0) || (((int)dbt->phase_seg2 - 1) < 0) ||
	      (((int)dbt->sjw - 1) < 0) || (((int)dbt->brp - 1) < 0);
	if (ret) {
		netdev_err(dev, "fast bittime configuration is incorrect\n");
			return -EINVAL;
	}

	data_bittiming_temp = ((dbt->phase_seg1 - 2) << CANFD_SEG_1_SHIFT) |
			      ((dbt->phase_seg2 - 1) << CANFD_SEG_2_SHIFT) |
			      ((dbt->sjw - 1) << CANFD_SJW_SHIFT) |
			      ((dbt->brp - 1) << CANFD_PRESC_SHIFT);
	writel(data_bittiming_temp, priv->base + CANFD_FSEG1_REG);
	canfd_reg_enable(priv->base, CANFD_TDC_REG, dbt->phase_seg1 + 1);

	netdev_dbg(dev, "calculate s_seg1 %#02x  s_seg2 %#02x  s_sjw %#02x  s_presc %#02x\n",
		   bt->phase_seg1 - 2, bt->phase_seg2, bt->sjw, bt->brp);
	netdev_dbg(dev, "calculate f_seg1 %#02x  f_seg2 %#02x  f_sjw %#02x  f_presc %#02x\n",
		   dbt->phase_seg1 - 2, dbt->phase_seg2, dbt->sjw, dbt->brp);

	/*print configured slow and fast bit rate*/
	netdev_dbg(dev, "slow bitrate regs: s_seg1-%#02x s_seg2-%#02x s_sjw-%#02x s_presc-%#02x\n",
		   readb(priv->base + CANFD_SSEG1_REG), readb(priv->base + CANFD_SSEG2_REG),
		   readb(priv->base + CANFD_SSJW_REG), readb(priv->base + CANFD_SPRESC_REG));
	netdev_dbg(dev, "fast bitrate regs: f_seg1-%#02x f_seg2-%#02x f_sjw-%#02x f_presc-%#02x\n",
		   readb(priv->base + CANFD_FSEG1_REG), readb(priv->base + CANFD_FSEG2_REG),
		   readb(priv->base + CANFD_FSJW_REG), readb(priv->base + CANFD_FPRESC_REG));

	return 0;
}

static int aic_canfd_start(struct net_device *dev)
{
	struct aic_priv *priv = netdev_priv(dev);
	int err;

	err = aic_canfd_set_bittiming(dev);
	if (err)
		return err;

	/* Set no reset mode */
	set_reset_mode(dev, CANFD_NO_RESET);
	if (netif_queue_stopped(dev))
		netif_wake_queue(dev);

	/* set Almost Full Warning Limit */
	canfd_reg_enable(priv->base, CANFD_LIMIT_REG, CANFD_LIMIT_AFWL_MASK);
	/* Programmable Error Warning Limit */
	canfd_reg_enable(priv->base, CANFD_LIMIT_REG, CANFD_LIMIT_EWL_MASK);

	/*the start state*/
	priv->can.state = CAN_STATE_ERROR_ACTIVE;
	/*interrupts enable*/
	canfd_reg_enable(priv->base, CANFD_RTIE_REG, CANFD_RTIE_ALL_MASK);
	/*Error Interrupts enable(Error Passive and Bus Error)*/
	canfd_reg_enable(priv->base, CANFD_ERRINT_REG, CANFD_ERRINT_EPIE_FLAG);
	canfd_reg_enable(priv->base, CANFD_ERRINT_REG, CANFD_ERRINT_BEIE_FLAG);

	/* enter the selected mode */
	switch (priv->run_mode) {
	case CANFD_RUNMODE_INTERNAL:
		canfd_reg_enable(priv->base, CANFD_CFG_STAT_REG, CANFD_CFG_LBMI_FLAG);
		canfd_reg_disable(priv->base, CANFD_CFG_STAT_REG, CANFD_CFG_LBME_FLAG);
		netdev_dbg(dev, "run mode is internal loopback %x\n",
			   readb(priv->base + CANFD_CFG_STAT_REG));
		break;
	case CANFD_RUNMODE_EXTERNAL:
		canfd_reg_enable(priv->base, CANFD_CFG_STAT_REG, CANFD_CFG_LBME_FLAG);
		canfd_reg_enable(priv->base, CANFD_RCTRL_REG, CANFD_RCTRL_SACK_FLAG);
		canfd_reg_disable(priv->base, CANFD_CFG_STAT_REG, CANFD_CFG_LBMI_FLAG);
		netdev_dbg(dev, "run mode is external loopback %x\n",
			   readb(priv->base + CANFD_CFG_STAT_REG));
		break;
	default:
		canfd_reg_disable(priv->base, CANFD_CFG_STAT_REG,
				  CANFD_CFG_LBME_FLAG & CANFD_CFG_LBMI_FLAG);
		break;
	}

	priv->can.state = CAN_STATE_ERROR_ACTIVE;

	return 0;
}

static int aic_can_stop(struct net_device *dev)
{
	struct aic_priv *priv = netdev_priv(dev);

	priv->can.state = CAN_STATE_STOPPED;
	/* enter reset mode */
	set_reset_mode(dev, CANFD_ACT_RESET);
	canfd_reg_disable(priv->base, CANFD_RTIE_REG, CANFD_RTIE_ALL_MASK);

	return 0;
}

static int canfd_set_xmit_mode(struct net_device *dev)
{
	struct aic_priv *priv = netdev_priv(dev);

	switch (priv->tx_mode) {
	case CANFD_TXMODE_FULL:
		canfd_reg_enable(priv->base, CANFD_TCTRL_REG, CANFD_TCTRL_TTTBM_FLAG);
		netdev_dbg(dev, "Full CAN mode\n");
		break;
	case CANFD_TXMODE_STB_FIFO:
		canfd_reg_disable(priv->base, CANFD_TCTRL_REG, CANFD_TCTRL_TTTBM_FLAG);
		canfd_reg_disable(priv->base, CANFD_TCTRL_REG, CANFD_TCTRL_TSMODE_FLAG);
		canfd_reg_enable(priv->base, CANFD_TCTRL_REG, CANFD_TCTRL_FD_ISO_FLAG);
		netdev_dbg(dev, "FIFO mode\n");
		break;
	case CANFD_TXMODE_STB_PRIO:
		canfd_reg_disable(priv->base, CANFD_TCTRL_REG, CANFD_TCTRL_TTTBM_FLAG);
		/* set TSMODE as 1->Priority mode */
		canfd_reg_enable(priv->base, CANFD_TCTRL_REG, CANFD_TCTRL_TSMODE_FLAG);
		canfd_reg_enable(priv->base, CANFD_TCTRL_REG, CANFD_TCTRL_FD_ISO_FLAG);
		netdev_dbg(dev, "Priority mode\n");
		break;
	case CANFD_TXMODE_PTB:
		canfd_reg_disable(priv->base, CANFD_TCTRL_REG, CANFD_TCTRL_FD_ISO_FLAG);
		netdev_dbg(dev, "PTB mode\n");
		break;
	default:
		break;
	}
	netdev_dbg(dev, "CANFD_TCTRL:%x\n", readb(priv->base + CANFD_TCTRL_REG));
	netdev_dbg(dev, "CANFD_TCMD:%x\n", readb(priv->base + CANFD_TCMD_REG));
	return 0;
}

static void canfd_tx_active(struct net_device *dev)
{
	struct aic_priv *priv = netdev_priv(dev);
	int ret = 0;
	void __iomem *base = priv->base;
	int tsstat_mask = CANFD_TCTRL_TSSTAT_MASK;

	if (priv->tx_mode == CANFD_TXMODE_PTB) {
		if (priv->tx_type != CANFD_TXTYPE_TTCAN) {
			canfd_reg_enable(base, CANFD_TCMD_REG, CANFD_TCMD_TPE_FLAG);
			while (readb(base + CANFD_TCMD_REG) & CANFD_TCMD_TPE_FLAG) {
				continue;
			};
		}
		return;
	}

	if (priv->tx_type == CANFD_TXTYPE_TSONE) {
		canfd_reg_enable(base, CANFD_TCMD_REG, CANFD_TCMD_TSONE_FLAG);
		while (readb(base + CANFD_TCMD_REG) & CANFD_TCMD_TSONE_FLAG) {
			continue;
		};
		return;
	}

	if (priv->tx_mode == CANFD_TXMODE_STB_FIFO || priv->tx_mode == CANFD_TXMODE_STB_PRIO) {
		ret = readb(base + CANFD_TCMD_REG) & CANFD_TCMD_TSALL_FLAG;
		if (ret == 0)
			canfd_reg_enable(base, CANFD_TCMD_REG, CANFD_TCMD_TSALL_FLAG);

		while ((readb(base + CANFD_TCTRL_REG) & tsstat_mask) == tsstat_mask) {
			continue;
		};
	}
}

/*Transmit a CANFD/CAN2.0 Message*/
void canfd_tx_load_msg_2_buf(struct net_device *dev, struct canfd_frame *cf, int can_or_canfd)
{
	struct aic_priv *priv = netdev_priv(dev);
	u32 temp = 0;
	int i = 0;
	int id = 0;
	int rtr = 0;
	int ide, fdf, brs, ttsen;
	int dlc = can_fd_len2dlc(cf->len);

	netdev_dbg(dev, "TX frame ID:%#x\n", cf->can_id);
	if (cf->can_id & CAN_EFF_FLAG) {
		id = cf->can_id & CAN_EFF_MASK; // extended frame format
		ide = 1;
	} else {
		id = cf->can_id & CAN_SFF_MASK; // standard frame format
		ide = 0;
	}

	if (can_or_canfd == CANFD_MASK) {
		ttsen = 1;
		fdf = 1; // mark CANFD frame
		brs = cf->flags & CANFD_BRS; // bit rate switch
	} else {
		ttsen = 1;
		fdf = 0; // mark CAN frame
		brs = 0;
		if (cf->can_id & CAN_RTR_FLAG)
			rtr = 1;
	}

	temp = ((ide & 0x1) << 7) | ((rtr & 0x1) << 6) | ((fdf & 0x1) << 5) |
	       ((brs & 0x1) << 4) | (dlc & 0xF);
	netdev_dbg(dev, "CANFD_TBUF1_REG:%#x\n", temp);

	if (priv->dma_mode_flag == CANFD_MODE_CPU) {
		writel(id | ((ttsen & 0x1) << 30), priv->base + CANFD_TBUF0_REG);
		writel(temp, priv->base + CANFD_TBUF1_REG);
	} else {
		netdev_dbg(dev, "dma tx_buf data:\n");
		priv->dma->tx_buf[0] = id | ((ttsen & 0x1) << 30);
		priv->dma->tx_buf[1] = temp;
		netdev_dbg(dev, " [%d] %x\n", 0, priv->dma->tx_buf[0]);
		netdev_dbg(dev, " [%d] %x\n", 1, priv->dma->tx_buf[1]);
	}

	if (rtr != 0)
		return;

	for (i = 0; i < (cf->len / 4) + (cf->len % 4); i++) {
		temp = (cf->data[i * 4] | (cf->data[i * 4 + 1] << 8) |
			(cf->data[i * 4 + 2] << 16) | (cf->data[i * 4 + 3] << 24));
		if (priv->dma_mode_flag == CANFD_MODE_CPU) {
			netdev_dbg(dev, "txdata%d:%x\n", i, temp);
			writel(temp, priv->base + CANFD_TBUF0_REG + 8 + i * 4);
		} else if (priv->dma_mode_flag == CANFD_MODE_DMA) {
			priv->dma->tx_buf[i + 2] = temp;
			netdev_dbg(dev, " [%d] %x\n", i + 2, priv->dma->tx_buf[i + 2]);
		}
	}
}

static void canfd_rx_dma_callback(void *arg)
{
	struct net_device *ndev = (struct net_device *)arg;
	struct aic_priv *priv = netdev_priv(ndev);
	struct aic_canfd_dma *dma = priv->dma;
	struct net_device_stats *stats = &ndev->stats;
	struct canfd_frame *cf; /* 32 bit CAN_ID + EFF/RTR/ERR flags */
	int rx_buf_index = 0;
	u32 control = 0;
	struct sk_buff *skb;
	u8 dlc;
	int i;

	control = dma->rx_buf[1];
	dlc = control & CANFD_RBUF1_DLC_MASK;

	/* allocate sk_buffer for canfd/can2.0 frame */
	if (control & CANFD_RBUF1_FDF_FLAG) {
		/* 1:CANFD */
		skb = alloc_canfd_skb(ndev, &cf);
	} else {
		/* 0:CAN 2.0 */
		skb = alloc_can_skb(ndev, (struct can_frame **)&cf);
	}

	if (!skb) {
		stats->rx_dropped++;
		return;
	}

	if (control & CANFD_RBUF1_IDE_FLAG) {
		/* extended frame */
		cf->can_id = dma->rx_buf[0] & CANFD_RBUF0_ID_EXT_MASK;
		cf->can_id |= CAN_EFF_FLAG;
	} else {
		/* standard frame */
		cf->can_id = dma->rx_buf[0] & CANFD_RBUF0_ID_STAND_MASK;
	}
	netdev_dbg(ndev, "dma rx_buf data:\n");
	netdev_dbg(ndev, " [%d] 0x%08x\n", 0, dma->rx_buf[0]);
	netdev_dbg(ndev, " [%d] 0x%08x\n", 1, dma->rx_buf[1]);

	if ((control & CANFD_RBUF1_RTR_FLAG) == 0) {
		for (i = 0; i < can_fd_dlc2len(dlc); i += 4) {
			*((u32 *)(cf->data + i)) = dma->rx_buf[rx_buf_index + 2];
			rx_buf_index++;
		}
	} else {
		cf->can_id |= CAN_RTR_FLAG;
	}

	cf->len = can_fd_dlc2len(dlc);
	stats->rx_bytes += cf->len;
	stats->rx_packets++;
	i = netif_rx(skb);
	if (i != NET_RX_SUCCESS)
		netdev_err(ndev, "netif_receive_skb return value is %d\n", i);
}

static int canfd_dma_read_data(struct net_device *ndev, int len)
{
	struct aic_priv *priv = netdev_priv(ndev);
	struct dma_async_tx_descriptor *rxdesc;
	struct aic_canfd_dma *dma = priv->dma;
	struct device *dev = priv->dev;

	dma->dma_len = len + CANFD_FRAME_HEAD_BYTES_LEN;
	dma->dma_transfer_dir = DMA_DEV_TO_MEM;
	dma->dma_data_dir = DMA_FROM_DEVICE;
	netdev_dbg(ndev, "len:%d\n", dma->dma_len);

	rxdesc = dmaengine_prep_slave_single(dma->chan_rx, dma->rx_dma_buf, dma->dma_len,
					     dma->dma_transfer_dir,
					     DMA_PREP_INTERRUPT | DMA_CTRL_ACK);
	if (!rxdesc) {
		dev_err(dev, "Not able to get desc for DMA rx_xfer\n");
		goto err_desc;
	}

	rxdesc->callback = canfd_rx_dma_callback;
	rxdesc->callback_param = ndev;
	if (dma_submit_error(dmaengine_submit(rxdesc))) {
		dev_err(dev, "DMA rx submit failed\n");
		goto err_submit;
	}

	dma_async_issue_pending(dma->chan_rx);
	return 0;

err_submit:
	dmaengine_terminate_all(dma->chan_rx);
err_desc:
	return -EINVAL;
}

static void canfd_tx_dma_callback(void *arg)
{
	struct net_device *ndev = (struct net_device *)arg;
	struct aic_priv *priv = netdev_priv(ndev);
	void __iomem *base = priv->base;

	if (priv->tx_type != CANFD_TXTYPE_TTCAN)
		canfd_tx_active(ndev);
	else
		canfd_reg_enable(base, CANFD_TCMD_REG, CANFD_TCMD_TSALL_FLAG);

	netif_wake_queue(ndev);
}

static int canfd_dma_write_data(struct net_device *ndev, int len)
{
	struct aic_priv *priv = netdev_priv(ndev);
	struct dma_async_tx_descriptor *txdesc;
	struct aic_canfd_dma *dma = priv->dma;
	struct device *dev = priv->dev;

	dma->dma_len = len + CANFD_FRAME_HEAD_BYTES_LEN;
	dma->dma_transfer_dir = DMA_MEM_TO_DEV;
	dma->dma_data_dir = DMA_TO_DEVICE;
	netdev_dbg(ndev, "len %d\n", dma->dma_len);

	txdesc = dmaengine_prep_slave_single(dma->chan_tx, dma->tx_dma_buf,
					     dma->dma_len, dma->dma_transfer_dir,
					     DMA_PREP_INTERRUPT | DMA_CTRL_ACK);
	if (!txdesc) {
		dev_err(dev, "Not able to get desc for DMA tx_xfer\n");
		goto err_desc;
	}

	txdesc->callback = canfd_tx_dma_callback;
	txdesc->callback_param = ndev;
	if (dma_submit_error(dmaengine_submit(txdesc))) {
		dev_err(dev, "DMA tx submit failed\n");
		goto err_submit;
	}

	dma_async_issue_pending(dma->chan_tx);
	return 0;

err_submit:
	dmaengine_terminate_sync(dma->chan_tx);
err_desc:
	return -EINVAL;
}

static int aic_canfd_dma_request(struct aic_priv *priv, int len)
{
	struct aic_canfd_dma *dma;
	struct device *dev = priv->dev;
	int ret;
	struct dma_slave_config dma_sconfig;

	dma = devm_kzalloc(dev, sizeof(*dma), GFP_KERNEL);
	if (!dma)
		return -1;

	dma->chan_tx = dma_request_chan(dev, "tx");
	if (IS_ERR(dma->chan_tx)) {
		ret = PTR_ERR(dma->chan_tx);
		if (ret != -ENODEV && ret != -EPROBE_DEFER)
			dev_err(dev, "can't request DMA tx channel (%d)\n", ret);
		goto fail_al;
	}
	memset(&dma_sconfig, 0, sizeof(dma_sconfig));
	dma_sconfig.dst_addr = priv->mem_res->start + CANFD_TBUF0_REG;
	dma_sconfig.dst_addr_width = DMA_SLAVE_BUSWIDTH_4_BYTES;
	dma_sconfig.dst_maxburst = 4;
	dma_sconfig.direction = DMA_MEM_TO_DEV;

	ret = dmaengine_slave_config(dma->chan_tx, &dma_sconfig);
	if (ret < 0) {
		dev_err(dev, "can't configure tx channel (%d)\n", ret);
		goto fail_tx;
	}

	dma->tx_buf = dma_alloc_coherent(dma->chan_tx->device->dev,
					 len, &dma->tx_dma_buf,
					 GFP_KERNEL);

	if (!dma->tx_buf) {
		dev_err(dev, "DMA tx_buf request failed\n");
		goto fail_tx;
	}

	dma->chan_rx = dma_request_chan(dev, "rx");
	if (IS_ERR(dma->chan_rx)) {
		ret = PTR_ERR(dma->chan_rx);
		if (ret != -ENODEV && ret != -EPROBE_DEFER)
			dev_err(dev, "can't request DMA rx channel (%d)\n", ret);
		goto fail_tx;
	}

	memset(&dma_sconfig, 0, sizeof(dma_sconfig));
	dma_sconfig.src_addr = priv->mem_res->start + CANFD_RBUF0_REG;
	dma_sconfig.src_addr_width = DMA_SLAVE_BUSWIDTH_4_BYTES;
	dma_sconfig.src_maxburst = 4;
	dma_sconfig.direction = DMA_DEV_TO_MEM;
	ret = dmaengine_slave_config(dma->chan_rx, &dma_sconfig);
	if (ret < 0) {
		dev_err(dev, "can't configure rx channel (%d)\n", ret);
		goto fail_rx;
	}

	dma->rx_buf = dma_alloc_coherent(dma->chan_rx->device->dev,
					 len, &dma->rx_dma_buf,
					 GFP_KERNEL);
	if (!dma->rx_buf) {
		dev_err(dev, "DMA rx_buf request failed\n");
		goto fail_rx;
	}

	priv->dma = dma;

	dev_info(dev, "using %s (tx) and %s (rx) for DMA transfers\n",
		 dma_chan_name(dma->chan_tx), dma_chan_name(dma->chan_rx));
	return 0;

fail_rx:
	if (dma->rx_buf) {
		dma_free_coherent(dma->chan_rx->device->dev,
				len, dma->rx_buf, dma->rx_dma_buf);
		dma->rx_buf = NULL;
	}
	dma_release_channel(dma->chan_rx);
fail_tx:
	if (dma->tx_buf) {
		dma_free_coherent(dma->chan_tx->device->dev,
				len, dma->tx_buf, dma->tx_dma_buf);
		dma->tx_buf = NULL;
	}
	dma_release_channel(dma->chan_tx);
fail_al:
	devm_kfree(dev, dma);
	priv->dma = NULL;

	return 0;
}

/* transmit a CANFD message.
 * Called when a packet needs to be transmitted.
 * Must return NETDEV_TX_OK , NETDEV_TX_BUSY.
 * [  can-id ] [flags] [len] [can data (up to 64 bytes]
 */
static netdev_tx_t aic_canfd_start_xmit(struct sk_buff *skb, struct net_device *dev)
{
	struct aic_priv *priv = netdev_priv(dev);
	int val;
	u32 dlc;
	struct canfd_frame *cf = (struct canfd_frame *)skb->data;
	struct net_device_stats *stats = &dev->stats;
	void __iomem *base = priv->base;

	netdev_dbg(dev, "CANFD Driver starts to send canfd/can 2.0 frame\n");

	netif_stop_queue(dev);
	if (can_dropped_invalid_skb(dev, skb))
		return NETDEV_TX_OK;

	if (priv->tx_type == CANFD_TXTYPE_TTCAN) {
		/* set TTTBM as 1->full TTCAN mode */
		canfd_reg_enable(base, CANFD_TCTRL_REG, CANFD_TCTRL_TTTBM_FLAG);
	} else {
		canfd_set_xmit_mode(dev);

		/*standby mode off*/
		val = readb(base + CANFD_TCMD_REG);
		val &= ~CANFD_TCMD_STBY_FLAG;
		writeb(val, base + CANFD_TCMD_REG);

		if (priv->tx_mode == CANFD_TXMODE_PTB) {
			canfd_reg_disable(base, CANFD_TCMD_REG, CANFD_TCMD_TBSEL_FLAG);
		} else {
			canfd_reg_enable(base, CANFD_TCMD_REG, CANFD_TCMD_TBSEL_FLAG);
		}

		// shall be switched only if the STB if empty
		if (readb(base + CANFD_TCTRL_REG) & CANFD_TCTRL_TSSTAT_MASK) {
			netdev_err(dev, "cannot modify fifo mode, wait...\n");
			while ((readb(base + CANFD_TCTRL_REG) & CANFD_TCTRL_TSSTAT_MASK) != 0) {
				continue;
			};
		}

		if (priv->tx_mode == CANFD_TXMODE_STB_FIFO) {
			canfd_reg_disable(base, CANFD_TCTRL_REG, CANFD_TCTRL_TSMODE_FLAG);
		} else {
			/* set TSMODE as 1->Priority mode */
			canfd_reg_enable(base, CANFD_TCTRL_REG, CANFD_TCTRL_TSMODE_FLAG);
		}
	}
	netdev_dbg(dev, "CANFD_TCTRL:%#x\n", readb(base + CANFD_TCTRL_REG));
	netdev_dbg(dev, "CANFD_TCMD:%#x\n", readb(base + CANFD_TCMD_REG));

	dlc = can_fd_len2dlc(cf->len);

	if (can_is_canfd_skb(skb)) {
		netdev_dbg(dev, "Sending canfd frame\n");
		canfd_tx_load_msg_2_buf(dev, cf, CANFD_MASK);
	} else {
		netdev_dbg(dev, "Sending can2.0 frame\n");
		canfd_tx_load_msg_2_buf(dev, cf, CAN_MASK);
	}

	if (priv->tx_mode == CANFD_TXMODE_STB_PRIO && priv->tx_type != CANFD_TXTYPE_TTCAN)
		// for prio mode,fill the buf before sent
		canfd_reg_enable(base, CANFD_TCMD_REG, CANFD_TCMD_TSALL_FLAG);

	if (priv->dma_mode_flag == CANFD_MODE_DMA) {
		aic_canfd_set_dma_request(priv, cf->len);
		canfd_dma_write_data(dev, cf->len);
	}

	if (priv->dma_mode_flag == CANFD_MODE_CPU) {
		if (priv->tx_type != CANFD_TXTYPE_TTCAN) {
			if (priv->tx_mode != CANFD_TXMODE_PTB)
				canfd_reg_enable(base, CANFD_TCTRL_REG, CANFD_TCTRL_TSNEXT_FLAG);
			canfd_tx_active(dev);
		} else {
			canfd_reg_enable(base, CANFD_TCMD_REG, CANFD_TCMD_TSALL_FLAG);
		}
	}

	stats->tx_bytes += cf->len;
	stats->tx_packets++;
	return NETDEV_TX_OK;
}

static int canfd_rx_interrupt(struct net_device *dev)
{
	struct aic_priv *priv = netdev_priv(dev);
	struct net_device_stats *stats = &dev->stats;
	struct canfd_frame *cf; /* 32 bit CAN_ID + EFF/RTR/ERR flags */
	u8 rx_status = 0;
	u32 control = 0;
	struct sk_buff *skb;
	u8 dlc;
	int i;

	rx_status = readb(priv->base + CANFD_RCTRL_REG);

	if (!(rx_status & CANFD_RCTRL_RSTAT_MASK))
		return 0;

	control = readl(priv->base + CANFD_RBUF1_REG);
	dlc = control & CANFD_RBUF1_DLC_MASK;
	netdev_dbg(dev, "%s CANFD_RBUF1_REG%#x\n", __func__, control);

	/* allocate sk_buffer for canfd/can2.0 frame */
	if (control & CANFD_RBUF1_FDF_FLAG) {
		/* 1:CANFD */
		skb = alloc_canfd_skb(dev, &cf);
	} else {
		/* 0:CAN 2.0 */
		skb = alloc_can_skb(dev, (struct can_frame **)&cf);
	}

	if (!skb) {
		stats->rx_dropped++;
		return 0;
	}

	if (control & CANFD_RBUF1_IDE_FLAG) {
		/* extended frame */
		cf->can_id = readl(priv->base + CANFD_RBUF0_REG) & CANFD_RBUF0_ID_EXT_MASK;
		cf->can_id |= CAN_EFF_FLAG;
	} else {
		/* standard frame */
		cf->can_id = readl(priv->base + CANFD_RBUF0_REG) & CANFD_RBUF0_ID_STAND_MASK;
	}

	if ((control & CANFD_RBUF1_RTR_FLAG) == 0) {
		for (i = 0; i < can_fd_dlc2len(dlc); i += 4) {
			*((u32 *)(cf->data +  i)) = readl(priv->base + CANFD_RBUF0_REG + 8 + i);
			netdev_dbg(dev, "rxdata%d: 0x%08x\n", i,
				   readl(priv->base + CANFD_RBUF0_REG + 8 + i));
		}
	} else {
		cf->can_id |= CAN_RTR_FLAG;
	}

	cf->len = can_fd_dlc2len(dlc);

	stats->rx_bytes += cf->len;
	stats->rx_packets++;
	i = netif_rx(skb);
	if (i != NET_RX_SUCCESS)
		// TODO: error handling
		netdev_err(dev, "netif_receive_skb return value is %d\n", i);

	netdev_dbg(dev, "RX frame ID:%#x\n", cf->can_id);
	canfd_reg_enable(priv->base, CANFD_RCTRL_REG, CANFD_RCTRL_RREL_FLAG);

	return 1;
}

static void aic_canfd_tx_interrupt(struct net_device *dev, u8 isr)
{
	struct aic_priv *priv = netdev_priv(dev);

	while (isr & (CANFD_RTIF_TPIF_FLAG | CANFD_RTIF_TSIF_FLAG)) {
		if (isr & CANFD_RTIF_TPIF_FLAG)
			canfd_clr_irq_flag(priv->base, CANFD_RTIF_REG, CANFD_RTIF_TPIF_FLAG);
		if (isr & CANFD_RTIF_TSIF_FLAG)
			canfd_clr_irq_flag(priv->base, CANFD_RTIF_REG, CANFD_RTIF_TSIF_FLAG);
		isr = readb(priv->base + CANFD_RTIF_REG);
	}
	netif_wake_queue(dev);
}

static int canfd_error_handle(struct net_device *dev, u8 rtif_status, u8 err_status)
{
	struct aic_priv *priv = netdev_priv(dev);
	struct net_device_stats *stats = &dev->stats;
	struct can_frame *cf;
	struct sk_buff *skb;
	u8 canfd_status = 0;
	enum can_state state = priv->can.state;
	enum can_state rx_state, tx_state;
	unsigned int rxerrcnt, txerrcnt;
	u8 errinfo, erralc;

	skb = alloc_can_err_skb(dev, &cf);
	if (!skb)
		return -ENOMEM;

	canfd_status = readb(priv->base + CANFD_CFG_STAT_REG);
	rxerrcnt = readb(priv->base + CANFD_RECNT_REG);
	txerrcnt = readb(priv->base + CANFD_TECNT_REG);
	errinfo = readb(priv->base + CANFD_EALCAP_REG);

	cf->data[6] = txerrcnt;
	cf->data[7] = rxerrcnt;

	if (rtif_status & CANFD_RTIF_ROIF_FLAG) {
		netdev_dbg(dev, "Data overflow interrupt\n");
		if (likely(skb)) {
			cf->can_id |= CAN_ERR_CRTL;
			cf->data[1] = CAN_ERR_CRTL_RX_OVERFLOW;
		}
		stats->rx_over_errors++;
		stats->rx_errors++;
	}

	if (err_status & CANFD_ERRINT_EPIF_FLAG) {
		priv->can.can_stats.error_passive++;
		netdev_dbg(dev, "Error passive interrupt\n");
		if (state == CAN_STATE_ERROR_PASSIVE)
			state = CAN_STATE_ERROR_WARNING;
		else
			state = CAN_STATE_ERROR_PASSIVE;
	}

	if (err_status & CANFD_ERRINT_EWARN_FLAG) {
		netdev_dbg(dev, "Error warning interrupt\n");
		state = CAN_STATE_ERROR_WARNING;
	} else {
		state = CAN_STATE_ERROR_ACTIVE;
	}

	if (err_status & CANFD_ERRINT_BEIF_FLAG) {
		netdev_dbg(dev, "Bus error interrupt\n");
		cf->can_id |= CAN_ERR_BUSOFF;
		state = CAN_STATE_BUS_OFF;
		priv->can.can_stats.bus_error++;
		stats->rx_errors++;

		switch (errinfo & CANFD_EALCAP_KOER_MASK) {
		case CANFD_EALCAP_KOER_NO:
			cf->data[2] |= CAN_ERR_PROT_UNSPEC;
			break;
		case CANFD_EALCAP_KOER_BIT:
			cf->can_id |= CAN_ERR_PROT;
			cf->data[2] |= CAN_ERR_PROT_BIT;
			break;
		case CANFD_EALCAP_KOER_FORMAT:
			cf->can_id |= CAN_ERR_PROT;
			cf->data[2] |= CAN_ERR_PROT_FORM;
			break;
		case CANFD_EALCAP_KOER_STUFF:
			cf->can_id |= CAN_ERR_PROT;
			cf->data[2] |= CAN_ERR_PROT_STUFF;
			break;
		default:
		/* The kernel macro does not include KOER_ACK & KOER_CRC */
			break;
		}
	}

	if (err_status & CANFD_ERRINT_ALIF_FLAG) {
		erralc = errinfo & CANFD_EALCAP_ALC_MASK;
		priv->can.can_stats.arbitration_lost++;
		stats->tx_errors++;
		cf->can_id |= CAN_ERR_LOSTARB;
		cf->data[0] = erralc & 0x1f;

		switch (erralc) {
		case CANFD_EALCAP_ALC_SRTR:
			cf->data[3] = CAN_ERR_PROT_LOC_SRTR;
			break;
		case CANFD_EALCAP_ALC_IDE:
			cf->data[3] = CAN_ERR_PROT_LOC_IDE;
			break;
		case CANFD_EALCAP_ALC_RTR:
			cf->data[3] = CAN_ERR_PROT_LOC_RTR;
			break;
		default:
			if (erralc <= CANFD_EALCAP_ALC_ID21)
				cf->data[3] = CAN_ERR_PROT_LOC_ID28_21;
			else if (erralc <= CANFD_EALCAP_ALC_ID18)
				cf->data[3] = CAN_ERR_PROT_LOC_ID20_18;
			else if (erralc <= CANFD_EALCAP_ALC_ID13)
				cf->data[3] = CAN_ERR_PROT_LOC_ID17_13;
			else if (erralc <= CANFD_EALCAP_ALC_ID5)
				cf->data[3] = CAN_ERR_PROT_LOC_ID12_05;
			else if (erralc <= CANFD_EALCAP_ALC_ID0)
				cf->data[3] = CAN_ERR_PROT_LOC_ID04_00;
			break;
		}
	}

	if (state != priv->can.state) {
		tx_state = txerrcnt >= rxerrcnt ? state : 0;
		rx_state = txerrcnt <= rxerrcnt ? state : 0;

		can_change_state(dev, cf, tx_state, rx_state);

		if (state == CAN_STATE_BUS_OFF)
			can_bus_off(dev);
	}
	stats->rx_packets++;
	stats->rx_bytes += cf->can_dlc;
	netif_rx(skb);

	return 0;
}

static irqreturn_t aic_canfd_interrupt(int irq, void *dev_id)
{
	struct net_device *dev = (struct net_device *)dev_id;
	struct aic_priv *priv = netdev_priv(dev);
	u8 rtif_sta, errint_sta, tcan;
	int rtif_handle = 0;
	int errint_handle = 0;
	int temp_val;

	/*read the value of interrupt status register and error interrupt register*/
	rtif_sta = readb(priv->base + CANFD_RTIF_REG);
	errint_sta = readb(priv->base + CANFD_ERRINT_REG);
	netdev_dbg(dev, "happened interrupt! rtif_sta%#x errint_sta%#x\n",
		   rtif_sta, errint_sta);

	/*check for tx interrupt and processing it*/
	if (rtif_sta & (CANFD_RTIF_TPIF_FLAG | CANFD_RTIF_TSIF_FLAG)) {
		aic_canfd_tx_interrupt(dev, rtif_sta);
		rtif_handle |= (CANFD_RTIF_TPIF_FLAG | CANFD_RTIF_TSIF_FLAG);
	}

	if (rtif_sta & CANFD_RTIF_AIF_FLAG) {
		canfd_clr_irq_flag(priv->base, CANFD_RTIF_REG, CANFD_RTIF_AIF_FLAG);
		rtif_handle |= CANFD_RTIF_AIF_FLAG;
	}

	if (rtif_sta & (CANFD_RTIF_RAFIF_FLAG | CANFD_RTIF_RFIF_FLAG | CANFD_RTIF_ROIF_FLAG)) {
		temp_val = CANFD_RTIF_RAFIF_FLAG | CANFD_RTIF_RFIF_FLAG | CANFD_RTIF_ROIF_FLAG;
		canfd_clr_irq_flag(priv->base, CANFD_RTIF_REG, temp_val);
		rtif_handle |= CANFD_RTIF_RAFIF_FLAG | CANFD_RTIF_RFIF_FLAG | CANFD_RTIF_ROIF_FLAG;
	}

	tcan = readb(priv->base + CANFD_TTCFG_REG);
	if (tcan & CANFD_TTCFG_TTIE_FLAG)
		canfd_clr_irq_flag(priv->base, CANFD_TTCFG_REG, CANFD_TTCFG_TTIE_FLAG);
	if (tcan & CANFD_TTCFG_TEIF_FLAG)
		canfd_clr_irq_flag(priv->base, CANFD_TTCFG_REG, CANFD_TTCFG_TEIF_FLAG);

	/*check for rx interrupt and processing it*/
	if (rtif_sta & CANFD_RTIF_RIF_FLAG) {
		if (priv->dma_mode_flag == CANFD_MODE_CPU) {
			canfd_rx_interrupt(dev);
		} else if (priv->dma_mode_flag == CANFD_MODE_DMA) {
			aic_canfd_set_dma_request(priv, 8);
			canfd_dma_read_data(dev, CANFD_FRAME_LENGHT_MAX);
		}
		canfd_clr_irq_flag(priv->base, CANFD_RTIF_REG, CANFD_RTIF_RIF_FLAG);
		rtif_handle |= CANFD_RTIF_RIF_FLAG;
	}

	if (rtif_sta & CANFD_RTIF_EIF_FLAG) {
		canfd_clr_irq_flag(priv->base, CANFD_RTIF_REG, CANFD_RTIF_EIF_FLAG);
		rtif_handle |= CANFD_RTIF_EIF_FLAG;
	}

	temp_val = CANFD_ERRINT_EPIF_FLAG | CANFD_ERRINT_BEIF_FLAG |
		   CANFD_ERRINT_EWARN_FLAG | CANFD_ERRINT_EPASS_FLAG | CANFD_ERRINT_ALIF_FLAG;
	if (errint_sta & temp_val) {
		canfd_clr_irq_flag(priv->base, CANFD_ERRINT_REG, errint_sta & temp_val);
		/* error interrupt */
		errint_handle |= temp_val;
		canfd_error_handle(dev, rtif_sta, errint_sta);
	}

	if (rtif_handle == 0 && errint_handle == 0) {
		netdev_err(dev, "Unhandled interrupt!");
		return IRQ_NONE;
	}

	return IRQ_HANDLED;
}

static int aic_canfd_open(struct net_device *dev)
{
	struct aic_priv *priv = netdev_priv(dev);
	struct can_bittiming *bt = &priv->can.bittiming;
	struct can_bittiming *dbt = &priv->can.data_bittiming;
	int err;

	netdev_dbg(dev, "slow bit rate setting is s_seg1 %#02x  s_seg2 %#02x  s_sjw %#02x  s_presc %#02x\n",
		   bt->phase_seg1, bt->phase_seg2, bt->sjw, bt->brp);
	netdev_dbg(dev, "fast bit rate setting is f_seg1 %#02x  f_seg2 %#02x  f_sjw %#02x  f_presc %#02x\n",
		   dbt->phase_seg1, dbt->phase_seg2, dbt->sjw, dbt->brp);

	/* common open */
	err = open_candev(dev);
	if (err)
		return err;

	err = request_irq(dev->irq, aic_canfd_interrupt, 0, dev->name, dev);
	if (err < 0) {
		netdev_err(dev, "request_irq err: %d\n", err);
		goto exit_irq;
	}

	/* turn on clocking for CAN module */
	err = clk_prepare_enable(priv->clk);
	if (err) {
		netdev_err(dev, "could not enable CANFD clock\n");
		goto exit_clock;
	}

	err = aic_canfd_start(dev);
	if (err) {
		netdev_err(dev, "could not start CANFD peripheral\n");
		goto exit_can_start;
	}

	netdev_dbg(dev, "CANFD opened\n");
	netif_start_queue(dev);

	return 0;

exit_can_start:
	clk_disable_unprepare(priv->clk);
exit_clock:
	free_irq(dev->irq, dev);
exit_irq:
	close_candev(dev);

	return err;
}

static int aic_canfd_close(struct net_device *dev)
{
	struct aic_priv *priv = netdev_priv(dev);

	netif_stop_queue(dev);
	aic_can_stop(dev);
	clk_disable_unprepare(priv->clk);
	netdev_dbg(dev, "CANFD closed\n");

	free_irq(dev->irq, dev);
	close_candev(dev);

	return 0;
}

static const struct net_device_ops aic_canfd_netdev_ops = {
	.ndo_open = aic_canfd_open,
	.ndo_stop = aic_canfd_close,
	.ndo_start_xmit = aic_canfd_start_xmit,
};

static const struct of_device_id aic_canfd_of_match[] = {
	{.compatible = "artinchip,aic-canfd"},
	{},
};

MODULE_DEVICE_TABLE(of, aic_canfd_of_match);

static int aic_canfd_parse_dt(struct aic_priv *priv)
{
	struct device *dev = priv->dev;
	struct device_node *np = dev->of_node;

	priv->available = of_device_is_available(np);
	if (!priv->available)
		dev_dbg(dev, "CANFD is unavailable.\n");
	dev_dbg(dev, "CANFD is available\n");

	if (of_property_read_bool(np, "aic,internal-loopback-mode")) {
		priv->run_mode = CANFD_RUNMODE_INTERNAL;
		dev_info(dev, "CANFD is internal loopback mode\n");
	} else if (of_property_read_bool(np, "aic,external-loopback-mode")) {
		priv->run_mode = CANFD_RUNMODE_EXTERNAL;
		dev_info(dev, "CANFD is external loopback mode\n");
	} else {
		priv->run_mode = CANFD_RUNMODE_NORMAL;
		dev_info(dev, "CANFD is normal mode\n");
	}

	//Full support for TTCAN.
	if (of_property_read_bool(np, "aic,xmit-full-mode")) {
		priv->tx_mode = CANFD_TXMODE_FULL;
		dev_info(dev, "CANFD is FULL-TTCAN mode\n");
	}

	//Frames are transmitted in the order they are written into the STB.
	if (of_property_read_bool(np, "aic,xmit-fifo-mode")) {
		priv->tx_mode = CANFD_TXMODE_STB_FIFO;
		dev_info(dev, "CANFD is STB-FIFO mode.\n");
	}

	//The frame with the highest priority in the STB is automatically transmitted first.
	if (of_property_read_bool(np, "aic,xmit-prio-mode")) {
		priv->tx_mode = CANFD_TXMODE_STB_PRIO;
		dev_info(dev, "CANFD is STB-PRIO mode.\n");
	}

	if (of_property_read_bool(np, "aic,xmit-ptb-mode")) {
		priv->tx_mode = CANFD_TXMODE_PTB;
		dev_info(dev, "CANFD is ptb mode which supports to send out of turn.\n");
	}

	if (of_property_read_bool(np, "aic,xmit-tsone-mode")) {
		priv->tx_type = CANFD_TXTYPE_TSONE;
		dev_info(dev, "CANFD is tsone mode which sends one frame at a time.\n");
	}

	if (of_property_read_bool(np, "aic,xmit-tsall-mode")) {
		priv->tx_type = CANFD_TXTYPE_TSALL;
		dev_info(dev, "CANFD is tsall mode which sends all frame at a time.\n");
	}

	if (of_property_read_bool(np, "aic,dma-mode")) {
		priv->dma_mode_flag = CANFD_MODE_DMA;
		dev_info(dev, "CANFD is DMA mode\n");
	} else {
		priv->dma_mode_flag = CANFD_MODE_CPU;
		dev_info(dev, "CANFD is CPU mode\n");
	}

	return 0;
}

static int aic_canfd_probe(struct platform_device *pdev)
{
	int err, irq;
	struct clk *clk;
	void __iomem *addr;
	struct resource *res;
	struct aic_priv *priv;
	struct net_device *ndev;
	struct reset_control *rst;
	struct device_node *np = pdev->dev.of_node;

	clk = of_clk_get(np, 0);
	if (IS_ERR(clk)) {
		dev_err(&pdev->dev, "unable to request clock\n");
		err = -ENODEV;
		goto exit;
	}

	irq = platform_get_irq(pdev, 0);
	if (irq < 0) {
		err = -ENODEV;
		goto exit;
	}

	rst = of_reset_control_get_exclusive(np, NULL);
	if (IS_ERR(rst)) {
		dev_err(&pdev->dev, "failed to get CANFD reset control\n");
		return PTR_ERR(rst);
	}

	err = reset_control_deassert(rst);
	if (err) {
		dev_err(&pdev->dev, "failed to deassert CANFD reset control\n");
		return -EINVAL;
	}

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	addr = devm_ioremap_resource(&pdev->dev, res);
	if (IS_ERR(addr)) {
		err = -EBUSY;
		goto exit;
	}

	ndev = alloc_candev(sizeof(struct aic_priv), 1);
	if (!ndev) {
		dev_err(&pdev->dev,
			"could not allocate memory for CANFD driver\n");
		err = -ENOMEM;
		goto exit;
	}

	ndev->netdev_ops = &aic_canfd_netdev_ops;
	ndev->irq = irq;
	ndev->flags |= IFF_ECHO;

	priv = netdev_priv(ndev);

	priv->dev = &pdev->dev;
	priv->pdev = pdev;
	priv->can.clock.freq = clk_get_rate(clk);
	//get the bittiming table, which shows bit-time-setting limitation in user space
	priv->can.bittiming_const = &aic_can_bittiming_const;
	priv->can.data_bittiming_const = &aic_can_data_bittiming_const;
	priv->base = addr;
	priv->mem_res = res;
	priv->clk = clk;
	priv->rst = rst;
	priv->tx_mode = CANFD_TXMODE_PTB;
	priv->can.ctrlmode_supported = CAN_CTRLMODE_FD | CAN_CTRLMODE_LOOPBACK;

	spin_lock_init(&priv->cmdreg_lock);

	platform_set_drvdata(pdev, ndev);
	SET_NETDEV_DEV(ndev, &pdev->dev);
	aic_canfd_parse_dt(priv);

	aic_canfd_dma_request(priv, CANFD_FRAME_LENGHT_MAX + CANFD_FRAME_HEAD_BYTES_LEN);
	err = register_candev(ndev);
	if (err) {
		dev_err(&pdev->dev, "register %s failed (err=%d)\n",
			AIC_CANFD_NAME, err);
		goto exit_free;
	}

	dev_info(&pdev->dev, "CANFD device registered (base=%p, irq=%d)\n",
		 priv->base, ndev->irq);

	dev_info(&pdev->dev, "ArtInChip CANFD Loaded.\n");

	return 0;

exit_free:
	free_candev(ndev);
exit:
	return err;
}

static int aic_canfd_remove(struct platform_device *pdev)
{
	struct net_device *ndev = platform_get_drvdata(pdev);

	unregister_netdev(ndev);
	free_candev(ndev);

	return 0;
}

static struct platform_driver aic_canfd_driver = {
	.driver = {
		.name = AIC_CANFD_NAME,
		.of_match_table = aic_canfd_of_match,
	},
	.probe = aic_canfd_probe,
	.remove = aic_canfd_remove,
};

module_platform_driver(aic_canfd_driver);

MODULE_DESCRIPTION("AIC CANFD controller driver");
MODULE_AUTHOR("Siyao Li <siyao.li@artinchip.com>");
MODULE_LICENSE("GPL");
