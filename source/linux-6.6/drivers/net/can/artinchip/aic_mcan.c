// SPDX-License-Identifier: GPL-2.0-only
/*
 * CAN bus driver for Bosch M_CAN controller in ArtInChip SoC
 *
 * Copyright (C) 2025-2026 ArtInChip Technology Co., Ltd.
 * Authors:  Deqiang Lin <deqiang.lin@artinchip.com>
 */

/* Bosch M_CAN user manual can be obtained from:
 * https://github.com/linux-can/can-doc/tree/master/m_can
 */

#include <linux/bitfield.h>
#include <linux/can/dev.h>
#include <linux/ethtool.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/netdevice.h>
#include <linux/of.h>
#include <linux/phy/phy.h>
#include <linux/pinctrl/consumer.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>
#include <linux/dmaengine.h>
#include <linux/dma-mapping.h>

#include "aic_mcan.h"
#include "aic_mcan_tsu.h"
#include "aic_mcan_dmu.h"

/* registers definition */
enum m_can_reg {
	M_CAN_CREL	= 0x0,
	M_CAN_ENDN	= 0x4,
	M_CAN_CUST	= 0x8,
	M_CAN_DBTP	= 0xc,
	M_CAN_TEST	= 0x10,
	M_CAN_RWD	= 0x14,
	M_CAN_CCCR	= 0x18,
	M_CAN_NBTP	= 0x1c,
	M_CAN_TSCC	= 0x20,
	M_CAN_TSCV	= 0x24,
	M_CAN_TOCC	= 0x28,
	M_CAN_TOCV	= 0x2c,
	M_CAN_ECR	= 0x40,
	M_CAN_PSR	= 0x44,
	/* TDCR Register only available for version >=3.1.x */
	M_CAN_TDCR	= 0x48,
	M_CAN_IR	= 0x50,
	M_CAN_IE	= 0x54,
	M_CAN_ILS	= 0x58,
	M_CAN_ILE	= 0x5c,
	M_CAN_GFC	= 0x80,
	M_CAN_SIDFC	= 0x84,
	M_CAN_XIDFC	= 0x88,
	M_CAN_XIDAM	= 0x90,
	M_CAN_HPMS	= 0x94,
	M_CAN_NDAT1	= 0x98,
	M_CAN_NDAT2	= 0x9c,
	M_CAN_RXF0C	= 0xa0,
	M_CAN_RXF0S	= 0xa4,
	M_CAN_RXF0A	= 0xa8,
	M_CAN_RXBC	= 0xac,
	M_CAN_RXF1C	= 0xb0,
	M_CAN_RXF1S	= 0xb4,
	M_CAN_RXF1A	= 0xb8,
	M_CAN_RXESC	= 0xbc,
	M_CAN_TXBC	= 0xc0,
	M_CAN_TXFQS	= 0xc4,
	M_CAN_TXESC	= 0xc8,
	M_CAN_TXBRP	= 0xcc,
	M_CAN_TXBAR	= 0xd0,
	M_CAN_TXBCR	= 0xd4,
	M_CAN_TXBTO	= 0xd8,
	M_CAN_TXBCF	= 0xdc,
	M_CAN_TXBTIE	= 0xe0,
	M_CAN_TXBCIE	= 0xe4,
	M_CAN_TXEFC	= 0xf0,
	M_CAN_TXEFS	= 0xf4,
	M_CAN_TXEFA	= 0xf8,
};

/* message ram configuration data length */
#define MRAM_CFG_LEN	8

/* Core Release Register (CREL) */
#define CREL_REL_MASK		GENMASK(31, 28)
#define CREL_STEP_MASK		GENMASK(27, 24)
#define CREL_SUBSTEP_MASK	GENMASK(23, 20)

/* Data Bit Timing & Prescaler Register (DBTP) */
#define DBTP_TDC		BIT(23)
#define DBTP_DBRP_MASK		GENMASK(20, 16)
#define DBTP_DTSEG1_MASK	GENMASK(12, 8)
#define DBTP_DTSEG2_MASK	GENMASK(7, 4)
#define DBTP_DSJW_MASK		GENMASK(3, 0)

/* Transmitter Delay Compensation Register (TDCR) */
#define TDCR_TDCO_MASK		GENMASK(14, 8)
#define TDCR_TDCF_MASK		GENMASK(6, 0)

/* Test Register (TEST) */
#define TEST_LBCK		BIT(4)

/* CC Control Register (CCCR) */
#define CCCR_TXP		BIT(14)
#define CCCR_TEST		BIT(7)
#define CCCR_DAR		BIT(6)
#define CCCR_MON		BIT(5)
#define CCCR_CSR		BIT(4)
#define CCCR_CSA		BIT(3)
#define CCCR_ASM		BIT(2)
#define CCCR_CCE		BIT(1)
#define CCCR_INIT		BIT(0)
/* for version 3.0.x */
#define CCCR_CMR_MASK		GENMASK(11, 10)
#define CCCR_CMR_CANFD		0x1
#define CCCR_CMR_CANFD_BRS	0x2
#define CCCR_CMR_CAN		0x3
#define CCCR_CME_MASK		GENMASK(9, 8)
#define CCCR_CME_CAN		0
#define CCCR_CME_CANFD		0x1
#define CCCR_CME_CANFD_BRS	0x2
/* for version >=3.1.x */
#define CCCR_EFBI		BIT(13)
#define CCCR_PXHD		BIT(12)
#define CCCR_BRSE		BIT(9)
#define CCCR_FDOE		BIT(8)
/* for version >=3.2.x */
#define CCCR_NISO		BIT(15)
/* for version >=3.3.x */
#define CCCR_WMM		BIT(11)
#define CCCR_UTSU		BIT(10)

/* Nominal Bit Timing & Prescaler Register (NBTP) */
#define NBTP_NSJW_MASK		GENMASK(31, 25)
#define NBTP_NBRP_MASK		GENMASK(24, 16)
#define NBTP_NTSEG1_MASK	GENMASK(15, 8)
#define NBTP_NTSEG2_MASK	GENMASK(6, 0)

/* Timestamp Counter Configuration Register (TSCC) */
#define TSCC_TCP_MASK		GENMASK(19, 16)
#define TSCC_TSS_MASK		GENMASK(1, 0)
#define TSCC_TSS_DISABLE	0x0
#define TSCC_TSS_INTERNAL	0x1
#define TSCC_TSS_EXTERNAL	0x2
/* Timestamp Counter Prescaler Max value */
#define TSCC_TCP_MAX		0xf

/* Timestamp Counter Value Register (TSCV) */
#define TSCV_TSC_MASK		GENMASK(15, 0)

/* Error Counter Register (ECR) */
#define ECR_RP			BIT(15)
#define ECR_REC_MASK		GENMASK(14, 8)
#define ECR_TEC_MASK		GENMASK(7, 0)

/* Protocol Status Register (PSR) */
#define PSR_BO		BIT(7)
#define PSR_EW		BIT(6)
#define PSR_EP		BIT(5)
#define PSR_LEC_MASK	GENMASK(2, 0)
#define PSR_DLEC_MASK	GENMASK(10, 8)

/* Interrupt Register (IR) */
#define IR_ALL_INT	0xffffffff

/* Renamed bits for versions > 3.1.x */
#define IR_ARA		BIT(29)
#define IR_PED		BIT(28)
#define IR_PEA		BIT(27)

/* Bits for version 3.0.x */
#define IR_STE		BIT(31)
#define IR_FOE		BIT(30)
#define IR_ACKE		BIT(29)
#define IR_BE		BIT(28)
#define IR_CRCE		BIT(27)
#define IR_WDI		BIT(26)
#define IR_BO		BIT(25)
#define IR_EW		BIT(24)
#define IR_EP		BIT(23)
#define IR_ELO		BIT(22)
#define IR_BEU		BIT(21)
#define IR_BEC		BIT(20)
#define IR_DRX		BIT(19)
#define IR_TOO		BIT(18)
#define IR_MRAF		BIT(17)
#define IR_TSW		BIT(16)
#define IR_TEFL		BIT(15)
#define IR_TEFF		BIT(14)
#define IR_TEFW		BIT(13)
#define IR_TEFN		BIT(12)
#define IR_TFE		BIT(11)
#define IR_TCF		BIT(10)
#define IR_TC		BIT(9)
#define IR_HPM		BIT(8)
#define IR_RF1L		BIT(7)
#define IR_RF1F		BIT(6)
#define IR_RF1W		BIT(5)
#define IR_RF1N		BIT(4)
#define IR_RF0L		BIT(3)
#define IR_RF0F		BIT(2)
#define IR_RF0W		BIT(1)
#define IR_RF0N		BIT(0)
#define IR_ERR_STATE	(IR_BO | IR_EW | IR_EP)

/* Interrupts for version 3.0.x */
#define IR_ERR_LEC_30X	(IR_STE	| IR_FOE | IR_ACKE | IR_BE | IR_CRCE)
#define IR_ERR_BUS_30X	(IR_ERR_LEC_30X | IR_WDI | IR_BEU | IR_BEC | \
			 IR_TOO | IR_MRAF | IR_TSW | IR_TEFL | IR_RF1L | \
			 IR_RF0L)
#define IR_ERR_ALL_30X	(IR_ERR_STATE | IR_ERR_BUS_30X)

/* Interrupts for version >= 3.1.x */
#define IR_ERR_LEC_31X	(IR_PED | IR_PEA)
#define IR_ERR_BUS_31X	(IR_ERR_LEC_31X | IR_WDI | IR_BEU | IR_BEC | \
			 IR_TOO | IR_MRAF | IR_TSW | IR_TEFL | IR_RF1L | \
			 IR_RF0L)
#define IR_ERR_ALL_31X	(IR_ERR_STATE | IR_ERR_BUS_31X)

/* Interrupt Line Select (ILS) */
#define ILS_ALL_INT0	0x0
#define ILS_ALL_INT1	0xFFFFFFFF

/* Interrupt Line Enable (ILE) */
#define ILE_EINT1	BIT(1)
#define ILE_EINT0	BIT(0)

/* Rx FIFO 0/1 Configuration (RXF0C/RXF1C) */
#define RXFC_FWM_MASK	GENMASK(30, 24)
#define RXFC_FS_MASK	GENMASK(22, 16)

/* Rx FIFO 0/1 Status (RXF0S/RXF1S) */
#define RXFS_RFL	BIT(25)
#define RXFS_FF		BIT(24)
#define RXFS_FPI_MASK	GENMASK(21, 16)
#define RXFS_FGI_MASK	GENMASK(13, 8)
#define RXFS_FFL_MASK	GENMASK(6, 0)

/* Rx Buffer / FIFO Element Size Configuration (RXESC) */
#define RXESC_RBDS_MASK		GENMASK(10, 8)
#define RXESC_F1DS_MASK		GENMASK(6, 4)
#define RXESC_F0DS_MASK		GENMASK(2, 0)
#define RXESC_64B		0x7
#define RXF0_DATA_SIZE		16	// Data Field Size in words

/* Tx Buffer Configuration (TXBC) */
#define TXBC_TFQS_MASK		GENMASK(29, 24)
#define TXBC_NDTB_MASK		GENMASK(21, 16)

/* Tx FIFO/Queue Status (TXFQS) */
#define TXFQS_TFQF		BIT(21)
#define TXFQS_TFQPI_MASK	GENMASK(20, 16)
#define TXFQS_TFGI_MASK		GENMASK(12, 8)
#define TXFQS_TFFL_MASK		GENMASK(5, 0)

/* Tx Buffer Element Size Configuration (TXESC) */
#define TXESC_TBDS_MASK		GENMASK(2, 0)
#define TXESC_TBDS_64B		0x7

/* Tx Event FIFO Configuration (TXEFC) */
#define TXEFC_EFWM_MASK		GENMASK(29, 24)
#define TXEFC_EFS_MASK		GENMASK(21, 16)

/* Tx Event FIFO Status (TXEFS) */
#define TXEFS_TEFL		BIT(25)
#define TXEFS_EFF		BIT(24)
#define TXEFS_EFGI_MASK		GENMASK(12, 8)
#define TXEFS_EFFL_MASK		GENMASK(5, 0)

/* Tx Event FIFO Acknowledge (TXEFA) */
#define TXEFA_EFAI_MASK		GENMASK(4, 0)

/* Message RAM Elements */
#define M_CAN_FIFO_ID		0x0
#define M_CAN_FIFO_DLC		0x4
#define M_CAN_FIFO_DATA		0x8

/* Rx Buffer Element */
/* R0 */
#define RX_BUF_ESI		BIT(31)
#define RX_BUF_XTD		BIT(30)
#define RX_BUF_RTR		BIT(29)
/* R1 */
#define RX_BUF_ANMF		BIT(31)
#define RX_BUF_FDF		BIT(21)
#define RX_BUF_BRS		BIT(20)
#define RX_BUF_RXTS_MASK	GENMASK(15, 0)

/* Tx Buffer Element */
/* T0 */
#define TX_BUF_ESI		BIT(31)
#define TX_BUF_XTD		BIT(30)
#define TX_BUF_RTR		BIT(29)
/* T1 */
#define TX_BUF_EFC		BIT(23)
#define TX_BUF_TSCE		BIT(22)
#define TX_BUF_FDF		BIT(21)
#define TX_BUF_BRS		BIT(20)
#define TX_BUF_MM_MASK		GENMASK(31, 24)
#define TX_BUF_DLC_MASK		GENMASK(19, 16)

/* Tx event FIFO Element */
/* E1 */
#define TX_EVENT_MM_MASK	GENMASK(31, 24)
#define TX_EVENT_TXTS_MASK	GENMASK(15, 0)
#define TX_EVENT_FDF		BIT(21)
#define TX_EVENT_DLC_MASK	GENMASK(19, 16)

/* Tx Event/Rx Buffer Element Timestamp */
#define TXE_RX_TS_MASK		GENMASK(15, 0)
#define TXE_RX_TSC		BIT(4)
#define TXE_RX_TSP		GENMASK(3, 0)

/* Hrtimer polling interval */
#define HRTIMER_POLL_INTERVAL_MS		1

#define STD_ID_MAX		0x7FF
#define EXT_ID_MAX		0x1FFFFFFF

/* Standard ID Filter Configuration (SIDFC) */
#define SIDFC_LSS_MASK		GENMASK(23, 16)
#define SIDFC_FLSSA_MASK	GENMASK(15, 2)

/* Extended ID Filter Configuration (XIDFC) */
#define XIDFC_LSE_MASK		GENMASK(22, 16)
#define XIDFC_FLESA_MASK	GENMASK(15, 2)

/* Standard Message ID Filter Element */
#define FILTER_SFT_MASK		GENMASK(31, 30)
#define FILTER_SFEC_MASK	GENMASK(29, 27)
#define FILTER_SFID1_MASK	GENMASK(26, 16)
#define FILTER_SSYNC		BIT(15)
#define FILTER_SFID2_MASK	GENMASK(10, 0)

/* Extended Message ID Filter Element */
#define FILTER_EFEC_MASK	GENMASK(31, 29)
#define FILTER_EFT_MASK		GENMASK(31, 30)
#define FILTER_ESYNC		BIT(29)
#define FILTER_EFID_MASK	GENMASK(28, 0)

/* The ID and DLC registers are adjacent in M_CAN FIFO memory,
 * and we can save a (potentially slow) bus round trip by combining
 * reads and writes to them.
 */
struct id_and_dlc {
	u32 id;
	u32 dlc;
};

static int aic_mcan_echo_tx_event(struct net_device *dev);

static int
aic_mcan_fifo_read(struct aic_mcan_dev *cdev,
		   unsigned int offset, void *val, size_t val_count)
{
	u32 *buf = NULL;
	int i = 0;

	if (!cdev || !val)
		return -EINVAL;

	if (val_count == 0)
		return 0;

	if (cdev->enable_dma && !cdev->read_mram_only) {
		buf = (u32 *)(cdev->buf_rx_txe + offset);
		for (i = 0; i < val_count; i++)
			((u32 *)val)[i] = buf[i];
		return 0;
	}

	if (cdev->enable_dmu && !cdev->read_mram_only)
		return aic_dmu_read_fifo(cdev, offset, val, val_count);

	return aic_mcan_read_mram(cdev, offset, val, val_count);
}

static int
aic_mcan_fifo_write(struct aic_mcan_dev *cdev,
		    unsigned int offset, const void *val, size_t val_count)
{
	u32 *buf = NULL;
	int i = 0;

	if (!cdev || !val)
		return -EINVAL;

	if (val_count == 0)
		return 0;

	if (cdev->enable_dma) {
		buf = (u32 *)(cdev->buf_tx + offset);
		for (i = 0; i < val_count; i++)
			buf[i] = ((u32 *)val)[i];
		return 0;
	}

	if (cdev->enable_dmu)
		return aic_dmu_write_fifo(cdev, offset, val, val_count);

	return aic_mcan_write_mram(cdev, offset, val, val_count);
}

static inline bool _m_can_tx_fifo_full(u32 txfqs)
{
	return !!(txfqs & TXFQS_TFQF);
}

static inline bool aic_mcan_tx_fifo_full(struct aic_mcan_dev *cdev)
{
	if (cdev->enable_dmu)
		return aic_dmu_tx_fifo_full(cdev);

	return _m_can_tx_fifo_full(aic_mcan_read(cdev, M_CAN_TXFQS));
}

/* Enable/Disable TSU usage in M_CAN */
static void aic_mcan_tsu_enable(struct aic_mcan_dev *cdev, bool enable)
{
	u32 value = 0;

	value = aic_mcan_read(cdev, M_CAN_CCCR);

	if (enable)
		value |= CCCR_UTSU;  // M_CAN: TSU enable
	else
		value &= ~CCCR_UTSU;

	// write back modified register values
	aic_mcan_write(cdev, M_CAN_CCCR, value);
}

static void aic_mcan_setup_filter(struct aic_mcan_dev *cdev)
{
	u32 value = 0;

	value = FIELD_PREP(SIDFC_LSS_MASK, cdev->std_filter_cnt) |
		cdev->mcfg[MRAM_SIDF].off;
	aic_mcan_write(cdev, M_CAN_SIDFC, value);

	value = FIELD_PREP(XIDFC_LSE_MASK, cdev->ext_filter_cnt) |
		cdev->mcfg[MRAM_XIDF].off;
	aic_mcan_write(cdev, M_CAN_XIDFC, value);
}

static u32 aic_mcan_get_timestamp(struct aic_mcan_dev *cdev, struct id_and_dlc *iad)
{
	u32 index = 0;

	if (cdev->enable_tsu) {
		if (!(iad->dlc & TXE_RX_TSC)) {
			netdev_warn(cdev->net, "No timestamp captured by TSU.\n");
			return 0;
		}
		index = FIELD_GET(TXE_RX_TSP, iad->dlc);
		return aic_tsu_get_timestamp(cdev, index);
	}
	return FIELD_GET(TXE_RX_TS_MASK, iad->dlc) * (TSCC_TCP_MAX + 1);
}

static void aic_mcan_config_enable(struct aic_mcan_dev *cdev, bool enable)
{
	u32 cccr = aic_mcan_read(cdev, M_CAN_CCCR);
	u32 timeout = 10;
	u32 val = 0;

	/* Clear the Clock stop request if it was set */
	if (cccr & CCCR_CSR)
		cccr &= ~CCCR_CSR;

	if (enable) {
		/* enable m_can configuration */
		aic_mcan_write(cdev, M_CAN_CCCR, cccr | CCCR_INIT);
		udelay(5);
		/* CCCR.CCE can only be set/reset while CCCR.INIT = '1' */
		aic_mcan_write(cdev, M_CAN_CCCR, cccr | CCCR_INIT | CCCR_CCE);
	} else {
		aic_mcan_write(cdev, M_CAN_CCCR, cccr & ~(CCCR_INIT | CCCR_CCE));
	}

	/* there's a delay for module initialization */
	if (enable)
		val = CCCR_INIT | CCCR_CCE;

	while ((aic_mcan_read(cdev, M_CAN_CCCR) & (CCCR_INIT | CCCR_CCE)) != val) {
		if (timeout == 0) {
			netdev_warn(cdev->net, "Failed to init module\n");
			return;
		}
		timeout--;
		udelay(1);
	}
}

static inline void aic_mcan_enable_all_int(struct aic_mcan_dev *cdev)
{
	/* Only interrupt line 0 is used in this driver */
	aic_mcan_write(cdev, M_CAN_ILE, ILE_EINT0);
}

static inline void aic_mcan_disable_all_int(struct aic_mcan_dev *cdev)
{
	aic_mcan_write(cdev, M_CAN_ILE, 0x0);
}

static void aic_mcan_clean(struct net_device *net)
{
	struct aic_mcan_dev *cdev = netdev_priv(net);

	if (cdev->tx_skb) {
		net->stats.tx_errors++;
		cdev->tx_skb = NULL;
	}
}

/* For peripherals, pass skb to rx-offload, which will push skb from
 * napi. For non-peripherals, RX is done in napi already, so push
 * directly. timestamp is used to ensure good skb ordering in
 * rx-offload and is ignored for non-peripherals.
 */
static void aic_mcan_receive_skb(struct aic_mcan_dev *cdev,
				 struct sk_buff *skb,
				 u32 timestamp)
{
	netif_receive_skb(skb);
}

static int aic_mcan_read_fifo(struct net_device *dev, u32 ele_base)
{
	struct net_device_stats *stats = &dev->stats;
	struct aic_mcan_dev *cdev = netdev_priv(dev);
	u32 dump_data[RXF0_DATA_SIZE] = {0};
	u32 read_word = 0, read_offset = 0;
	struct id_and_dlc fifo_header;
	struct canfd_frame *cf;
	struct sk_buff *skb;
	u32 timestamp = 0;
	int err;

	err = aic_mcan_fifo_read(cdev, ele_base + M_CAN_FIFO_ID,
				 &fifo_header, 2);
	if (err)
		goto out_fail;

	if (fifo_header.dlc & RX_BUF_FDF)
		skb = alloc_canfd_skb(dev, &cf);
	else
		skb = alloc_can_skb(dev, (struct can_frame **)&cf);
	if (!skb) {
		stats->rx_dropped++;
		return 0;
	}

	if (fifo_header.dlc & RX_BUF_FDF)
		cf->len = can_fd_dlc2len((fifo_header.dlc >> 16) & 0x0F);
	else
		cf->len = can_cc_dlc2len((fifo_header.dlc >> 16) & 0x0F);

	if (fifo_header.id & RX_BUF_XTD)
		cf->can_id = (fifo_header.id & CAN_EFF_MASK) | CAN_EFF_FLAG;
	else
		cf->can_id = (fifo_header.id >> 18) & CAN_SFF_MASK;

	if (fifo_header.id & RX_BUF_ESI) {
		cf->flags |= CANFD_ESI;
		netdev_dbg(dev, "ESI Error\n");
	}

	if (!(fifo_header.dlc & RX_BUF_FDF) && (fifo_header.id & RX_BUF_RTR)) {
		cf->can_id |= CAN_RTR_FLAG;
		read_word = RXF0_DATA_SIZE;
		read_offset = 0;
	} else {
		if (fifo_header.dlc & RX_BUF_BRS)
			cf->flags |= CANFD_BRS;

		read_word = DIV_ROUND_UP(cf->len, 4);
		err = aic_mcan_fifo_read(cdev, ele_base + M_CAN_FIFO_DATA,
					 cf->data, read_word);
		if (err)
			goto out_free_skb;

		read_offset = read_word * 4;
		read_word = RXF0_DATA_SIZE - read_word;
		stats->rx_bytes += cf->len;
	}
	stats->rx_packets++;

	// Must always read total fifo element when use dmu
	if (cdev->enable_dmu && !cdev->enable_dma)
		aic_mcan_fifo_read(cdev,
				   ele_base + M_CAN_FIFO_DATA + read_offset,
				   dump_data, read_word);

	if (fifo_header.dlc & RX_BUF_ANMF)
		netdev_dbg(dev, "Receive non-match message, ID: 0x%x\n",
			   cf->can_id & CAN_EFF_MASK);

	timestamp = aic_mcan_get_timestamp(cdev, &fifo_header);
	netdev_dbg(cdev->net, "Rx timestamp 0x%08x\n", timestamp);
	aic_mcan_receive_skb(cdev, skb, timestamp);

	return 0;

out_free_skb:
	kfree_skb(skb);
out_fail:
	netdev_err(dev, "FIFO read returned %d\n", err);
	return err;
}

static void aic_mcan_rx_dma_callback(void *arg)
{
	struct aic_mcan_dev *cdev = (struct aic_mcan_dev *)arg;
	int err = 0;
	int i = 0;

	netdev_dbg(cdev->net, "Rx DMA callback\n");
	for (i = 0; i < cdev->watermark_rx; ++i) {
		err = aic_mcan_read_fifo(cdev->net, i * RXF0_ELEMENT_SIZE);
		if (err) {
			netdev_err(cdev->net, "FIFO read failed\n");
			break;
		}
	}
	aic_mcan_enable_all_int(cdev);
}

static int aic_mcan_rx_active_dma(struct aic_mcan_dev *cdev)
{
	struct dma_async_tx_descriptor *txdesc;
	struct device *dev = cdev->dev;
	int ret = 0;

	if (cdev->read_mram_only)
		return 0;

	txdesc = dmaengine_prep_slave_sg(cdev->chan_rx, cdev->sg_rx,
					 cdev->watermark_rx,
					 DMA_DEV_TO_MEM,
					 DMA_PREP_INTERRUPT | DMA_CTRL_ACK);
	if (!txdesc) {
		dev_err(dev, "Not able to get desc for DMA rx_xfer\n");
		return -EINVAL;
	}

	txdesc->callback = aic_mcan_rx_dma_callback;
	txdesc->callback_param = cdev;
	ret = dma_submit_error(dmaengine_submit(txdesc));
	if (ret) {
		dmaengine_terminate_sync(cdev->chan_rx);
		dev_err(dev, "DMA rx submit failed\n");
		return ret;
	}

	dma_async_issue_pending(cdev->chan_rx);
	return 0;
}

static int aic_mcan_do_rx_poll(struct net_device *dev, int quota)
{
	struct aic_mcan_dev *cdev = netdev_priv(dev);
	int ack_fgi = -1;
	u32 ele_base = 0;
	u32 rx_count;
	u32 pkts = 0;
	int err = 0;
	u32 rxfs;
	u32 fgi;
	int i;

	if (cdev->enable_dmu && !cdev->read_mram_only) {
		while (!aic_dmu_rx_fifo_empty(cdev, DMU_ELEMENT_RX0) && quota > 0) {
			err = aic_mcan_read_fifo(dev, MCAN_DMU_RX0_ELEMENT);
			if (err)
				break;
			quota--;
			pkts++;
		}
	} else {
		rxfs = aic_mcan_read(cdev, M_CAN_RXF0S);
		if (!(rxfs & RXFS_FFL_MASK)) {
			netdev_dbg(dev, "no messages in fifo0\n");
			return 0;
		}

		rx_count = FIELD_GET(RXFS_FFL_MASK, rxfs);
		fgi = FIELD_GET(RXFS_FGI_MASK, rxfs);

		for (i = 0; i < rx_count && quota > 0; ++i) {
			ele_base = cdev->mcfg[MRAM_RXF0].off + fgi * RXF0_ELEMENT_SIZE;
			err = aic_mcan_read_fifo(dev, ele_base);
			if (err)
				break;

			quota--;
			pkts++;
			ack_fgi = fgi;
			fgi = (++fgi >= cdev->mcfg[MRAM_RXF0].num ? 0 : fgi);
		}

		if (ack_fgi != -1)
			aic_mcan_write(cdev, M_CAN_RXF0A, ack_fgi);
	}

	if (err)
		return err;

	return pkts;
}

static int aic_mcan_handle_lost_msg(struct net_device *dev)
{
	struct aic_mcan_dev *cdev = netdev_priv(dev);
	struct net_device_stats *stats = &dev->stats;
	struct sk_buff *skb;
	struct can_frame *frame;
	u32 timestamp = 0;

	netdev_err(dev, "msg lost in rxf0\n");

	stats->rx_errors++;
	stats->rx_over_errors++;

	skb = alloc_can_err_skb(dev, &frame);
	if (unlikely(!skb))
		return 0;

	frame->can_id |= CAN_ERR_CRTL;
	frame->data[1] = CAN_ERR_CRTL_RX_OVERFLOW;

	aic_mcan_receive_skb(cdev, skb, timestamp);

	return 1;
}

static int aic_mcan_handle_lec_err(struct net_device *dev,
				   enum m_can_lec_type lec_type)
{
	struct aic_mcan_dev *cdev = netdev_priv(dev);
	struct net_device_stats *stats = &dev->stats;
	struct can_frame *cf;
	struct sk_buff *skb;
	u32 timestamp = 0;

	cdev->can.can_stats.bus_error++;
	stats->rx_errors++;

	/* propagate the error condition to the CAN stack */
	skb = alloc_can_err_skb(dev, &cf);
	if (unlikely(!skb))
		return 0;

	/* check for 'last error code' which tells us the
	 * type of the last error to occur on the CAN bus
	 */
	cf->can_id |= CAN_ERR_PROT | CAN_ERR_BUSERROR;

	switch (lec_type) {
	case LEC_STUFF_ERROR:
		netdev_dbg(dev, "stuff error\n");
		cf->data[2] |= CAN_ERR_PROT_STUFF;
		break;
	case LEC_FORM_ERROR:
		netdev_dbg(dev, "form error\n");
		cf->data[2] |= CAN_ERR_PROT_FORM;
		break;
	case LEC_ACK_ERROR:
		netdev_dbg(dev, "ack error\n");
		cf->data[3] = CAN_ERR_PROT_LOC_ACK;
		break;
	case LEC_BIT1_ERROR:
		netdev_dbg(dev, "bit1 error\n");
		cf->data[2] |= CAN_ERR_PROT_BIT1;
		break;
	case LEC_BIT0_ERROR:
		netdev_dbg(dev, "bit0 error\n");
		cf->data[2] |= CAN_ERR_PROT_BIT0;
		break;
	case LEC_CRC_ERROR:
		netdev_dbg(dev, "CRC error\n");
		cf->data[3] = CAN_ERR_PROT_LOC_CRC_SEQ;
		break;
	default:
		break;
	}

	aic_mcan_receive_skb(cdev, skb, timestamp);

	return 1;
}

static int _mcan_get_berr_cnt(const struct net_device *dev,
			      struct can_berr_counter *bec)
{
	struct aic_mcan_dev *cdev = netdev_priv(dev);
	unsigned int ecr;

	ecr = aic_mcan_read(cdev, M_CAN_ECR);
	bec->rxerr = FIELD_GET(ECR_REC_MASK, ecr);
	bec->txerr = FIELD_GET(ECR_TEC_MASK, ecr);

	return 0;
}

static int aic_mcan_clk_start(struct aic_mcan_dev *cdev)
{
	if (cdev->pm_clock_support == 0)
		return 0;

	return pm_runtime_resume_and_get(cdev->dev);
}

static void aic_mcan_clk_stop(struct aic_mcan_dev *cdev)
{
	if (cdev->pm_clock_support)
		pm_runtime_put_sync(cdev->dev);
}

int aic_mcan_add_std_filter(struct aic_mcan_dev *cdev,
			    enum mcan_filter_type_t type,
			    u32 id, u32 mask)
{
	unsigned int ele_base = 0;
	u32 std = 0;
	int err = 0;

	if (cdev->opened)
		return -EBUSY;

	if (cdev->std_filter_cnt >= cdev->mcfg[MRAM_SIDF].num)
		return -EBUSY;

	if (type == FILTER_TYPE_RANGE && id > mask)
		return -EINVAL;

	if (id > STD_ID_MAX || mask > STD_ID_MAX)
		return -EINVAL;

	err = aic_mcan_clk_start(cdev);
	if (err)
		return err;

	std = FIELD_PREP(FILTER_SFT_MASK, type) |
		FIELD_PREP(FILTER_SFEC_MASK, FILTER_CFG_STORE_RXF0) |
		FIELD_PREP(FILTER_SFID1_MASK, id) |
		FIELD_PREP(FILTER_SFID2_MASK, mask);
	if (cdev->enable_tsu)
		std |= FIELD_PREP(FILTER_SSYNC, 1);

	ele_base = cdev->mcfg[MRAM_SIDF].off + cdev->std_filter_cnt * 4;
	aic_mcan_write_mram(cdev, ele_base, &std, 1);

	cdev->std_filter_cnt++;
	aic_mcan_clk_stop(cdev);
	return 0;
}

int aic_mcan_add_ext_filter(struct aic_mcan_dev *cdev,
			    enum mcan_filter_type_t type,
			    u32 id, u32 mask)
{
	unsigned int ele_base = 0;
	u32 ext[2] = {0};
	int err = 0;

	if (cdev->opened)
		return -EBUSY;

	if (cdev->ext_filter_cnt >= cdev->mcfg[MRAM_XIDF].num)
		return -EBUSY;

	if (type == FILTER_TYPE_RANGE && id > mask)
		return -EINVAL;

	if (id > EXT_ID_MAX || mask > EXT_ID_MAX)
		return -EINVAL;

	err = aic_mcan_clk_start(cdev);
	if (err)
		return err;

	ext[0] = FIELD_PREP(FILTER_EFEC_MASK, FILTER_CFG_STORE_RXF0) |
		FIELD_PREP(FILTER_EFID_MASK, id);
	ext[1] = FIELD_PREP(FILTER_EFT_MASK, type) |
		FIELD_PREP(FILTER_EFID_MASK, mask);
	if (cdev->enable_tsu)
		ext[1] |= FIELD_PREP(FILTER_ESYNC, 1);

	ele_base = cdev->mcfg[MRAM_XIDF].off + cdev->ext_filter_cnt * 8;
	aic_mcan_write_mram(cdev, ele_base, &ext, 2);

	cdev->ext_filter_cnt++;
	aic_mcan_clk_stop(cdev);
	return 0;
}

int aic_mcan_clear_filter(struct aic_mcan_dev *cdev)
{
	int ele_base = 0;
	u32 val[2] = {0};
	int err = 0;
	int i = 0;

	if (cdev->opened)
		return -EBUSY;

	err = aic_mcan_clk_start(cdev);
	if (err)
		return err;

	for (i = 0; i < cdev->std_filter_cnt; i++) {
		ele_base = cdev->mcfg[MRAM_SIDF].off + i * 4;
		aic_mcan_write_mram(cdev, ele_base, val, 1);
	}
	cdev->std_filter_cnt = 0;

	for (i = 0; i < cdev->ext_filter_cnt; i++) {
		ele_base = cdev->mcfg[MRAM_XIDF].off + i * 8;
		aic_mcan_write_mram(cdev, ele_base, val, 2);
	}
	cdev->ext_filter_cnt = 0;
	aic_mcan_clk_stop(cdev);
	return 0;
}
static int aic_mcan_get_berr_cnt(const struct net_device *dev,
				 struct can_berr_counter *bec)
{
	struct aic_mcan_dev *cdev = netdev_priv(dev);
	int err;

	err = aic_mcan_clk_start(cdev);
	if (err)
		return err;

	_mcan_get_berr_cnt(dev, bec);

	aic_mcan_clk_stop(cdev);

	return 0;
}

static int aic_mcan_handle_state_change(struct net_device *dev,
					enum can_state new_state)
{
	struct aic_mcan_dev *cdev = netdev_priv(dev);
	struct can_frame *cf;
	struct sk_buff *skb;
	struct can_berr_counter bec;
	unsigned int ecr;
	u32 timestamp = 0;

	switch (new_state) {
	case CAN_STATE_ERROR_WARNING:
		/* error warning state */
		cdev->can.can_stats.error_warning++;
		cdev->can.state = CAN_STATE_ERROR_WARNING;
		break;
	case CAN_STATE_ERROR_PASSIVE:
		/* error passive state */
		cdev->can.can_stats.error_passive++;
		cdev->can.state = CAN_STATE_ERROR_PASSIVE;
		break;
	case CAN_STATE_BUS_OFF:
		/* bus-off state */
		cdev->can.state = CAN_STATE_BUS_OFF;
		aic_mcan_disable_all_int(cdev);
		cdev->can.can_stats.bus_off++;
		can_bus_off(dev);
		break;
	default:
		break;
	}

	/* propagate the error condition to the CAN stack */
	skb = alloc_can_err_skb(dev, &cf);
	if (unlikely(!skb))
		return 0;

	_mcan_get_berr_cnt(dev, &bec);

	switch (new_state) {
	case CAN_STATE_ERROR_WARNING:
		/* error warning state */
		cf->can_id |= CAN_ERR_CRTL | CAN_ERR_CNT;
		cf->data[1] = (bec.txerr > bec.rxerr) ?
			CAN_ERR_CRTL_TX_WARNING :
			CAN_ERR_CRTL_RX_WARNING;
		cf->data[6] = bec.txerr;
		cf->data[7] = bec.rxerr;
		break;
	case CAN_STATE_ERROR_PASSIVE:
		/* error passive state */
		cf->can_id |= CAN_ERR_CRTL | CAN_ERR_CNT;
		ecr = aic_mcan_read(cdev, M_CAN_ECR);
		if (ecr & ECR_RP)
			cf->data[1] |= CAN_ERR_CRTL_RX_PASSIVE;
		if (bec.txerr > 127)
			cf->data[1] |= CAN_ERR_CRTL_TX_PASSIVE;
		cf->data[6] = bec.txerr;
		cf->data[7] = bec.rxerr;
		break;
	case CAN_STATE_BUS_OFF:
		/* bus-off state */
		cf->can_id |= CAN_ERR_BUSOFF;
		break;
	default:
		break;
	}

	aic_mcan_receive_skb(cdev, skb, timestamp);

	return 1;
}

static int aic_mcan_handle_state_errors(struct net_device *dev, u32 psr)
{
	struct aic_mcan_dev *cdev = netdev_priv(dev);
	int work_done = 0;

	if (psr & PSR_EW && cdev->can.state != CAN_STATE_ERROR_WARNING) {
		netdev_dbg(dev, "entered error warning state\n");
		work_done += aic_mcan_handle_state_change(dev,
						       CAN_STATE_ERROR_WARNING);
	}

	if (psr & PSR_EP && cdev->can.state != CAN_STATE_ERROR_PASSIVE) {
		netdev_dbg(dev, "entered error passive state\n");
		work_done += aic_mcan_handle_state_change(dev,
						       CAN_STATE_ERROR_PASSIVE);
	}

	if (psr & PSR_BO && cdev->can.state != CAN_STATE_BUS_OFF) {
		netdev_dbg(dev, "entered error bus off state\n");
		work_done += aic_mcan_handle_state_change(dev,
						       CAN_STATE_BUS_OFF);
	}

	return work_done;
}

static void aic_mcan_handle_other_err(struct net_device *dev, u32 irqstatus)
{
	if (irqstatus & IR_WDI)
		netdev_err(dev, "Message RAM Watchdog event due to missing READY\n");
	if (irqstatus & IR_BEU)
		netdev_err(dev, "Bit Error Uncorrected\n");
	if (irqstatus & IR_BEC)
		netdev_err(dev, "Bit Error Corrected\n");
	if (irqstatus & IR_TOO)
		netdev_err(dev, "Timeout reached\n");
	if (irqstatus & IR_MRAF)
		netdev_err(dev, "Message RAM access failure occurred\n");
}

static inline bool is_lec_err(u8 lec)
{
	return lec != LEC_NO_ERROR && lec != LEC_NO_CHANGE;
}

static inline bool is_protocol_err(u32 irqstatus)
{
	return irqstatus & IR_ERR_LEC_31X;
}

static int aic_mcan_handle_protocol_error(struct net_device *dev, u32 irqstatus)
{
	struct net_device_stats *stats = &dev->stats;
	struct aic_mcan_dev *cdev = netdev_priv(dev);
	struct can_frame *cf;
	struct sk_buff *skb;
	u32 timestamp = 0;

	/* propagate the error condition to the CAN stack */
	skb = alloc_can_err_skb(dev, &cf);

	/* update tx error stats since there is protocol error */
	stats->tx_errors++;

	/* update arbitration lost status */
	if (irqstatus & IR_PEA) {
		netdev_dbg(dev, "Protocol error in Arbitration fail\n");
		cdev->can.can_stats.arbitration_lost++;
		if (skb) {
			cf->can_id |= CAN_ERR_LOSTARB;
			cf->data[0] |= CAN_ERR_LOSTARB_UNSPEC;
		}
	}

	if (unlikely(!skb)) {
		netdev_dbg(dev, "allocation of skb failed\n");
		return 0;
	}

	aic_mcan_receive_skb(cdev, skb, timestamp);

	return 1;
}

static int aic_mcan_handle_bus_errors(struct net_device *dev, u32 irqstatus,
				      u32 psr)
{
	struct aic_mcan_dev *cdev = netdev_priv(dev);
	int work_done = 0;

	if (irqstatus & IR_RF0L)
		work_done += aic_mcan_handle_lost_msg(dev);

	/* handle lec errors on the bus */
	if (cdev->can.ctrlmode & CAN_CTRLMODE_BERR_REPORTING) {
		u8 lec = FIELD_GET(PSR_LEC_MASK, psr);
		u8 dlec = FIELD_GET(PSR_DLEC_MASK, psr);

		if (is_lec_err(lec)) {
			netdev_dbg(dev, "Arbitration phase error detected\n");
			work_done += aic_mcan_handle_lec_err(dev, lec);
		}

		if (is_lec_err(dlec)) {
			netdev_dbg(dev, "Data phase error detected\n");
			work_done += aic_mcan_handle_lec_err(dev, dlec);
		}
	}

	/* handle protocol errors in arbitration phase */
	if ((cdev->can.ctrlmode & CAN_CTRLMODE_BERR_REPORTING) &&
	    is_protocol_err(irqstatus))
		work_done += aic_mcan_handle_protocol_error(dev, irqstatus);

	/* other unproccessed error interrupts */
	aic_mcan_handle_other_err(dev, irqstatus);

	return work_done;
}

static void aic_mcan_handle_all_errors(struct net_device *dev, u32 irqstatus)
{
	struct aic_mcan_dev *cdev = netdev_priv(dev);

	if (irqstatus & IR_ERR_STATE)
		aic_mcan_handle_state_errors(dev,
					     aic_mcan_read(cdev, M_CAN_PSR));

	if (irqstatus & IR_ERR_BUS_30X)
		aic_mcan_handle_bus_errors(dev, irqstatus,
					   aic_mcan_read(cdev, M_CAN_PSR));
}

static int aic_mcan_rx_handler(struct net_device *dev, int quota, u32 irqstatus)
{
	int rx_work_or_err;
	int work_done = 0;

	if (!irqstatus)
		goto end;

	if (irqstatus & IR_RF0W) {
		rx_work_or_err = aic_mcan_do_rx_poll(dev, (quota - work_done));
		if (rx_work_or_err < 0)
			return rx_work_or_err;

		work_done += rx_work_or_err;
	}
end:
	return work_done;
}

static int aic_mcan_poll(struct napi_struct *napi, int quota)
{
	struct net_device *dev = napi->dev;
	struct aic_mcan_dev *cdev = netdev_priv(dev);
	int work_done;
	u32 irqstatus;

	irqstatus = cdev->irqstatus | aic_mcan_read(cdev, M_CAN_IR);

	if (irqstatus & IR_TEFW)
		aic_mcan_echo_tx_event(dev);

	work_done = aic_mcan_rx_handler(dev, quota, irqstatus);

	/* Don't re-enable interrupts if the driver had a fatal error
	 * (e.g., FIFO read failure).
	 */
	if (work_done >= 0 && work_done < quota) {
		napi_complete_done(napi, work_done);
		aic_mcan_enable_all_int(cdev);
	}

	return work_done;
}

/* Echo tx skb and update net stats. Peripherals use rx-offload for
 * echo. timestamp is used for peripherals to ensure correct ordering
 * by rx-offload, and is ignored for non-peripherals.
 */
static void aic_mcan_tx_update_stats(struct aic_mcan_dev *cdev,
				     unsigned int tx_bytes,
				     u32 timestamp)
{
	struct net_device *dev = cdev->net;
	struct net_device_stats *stats = &dev->stats;

	stats->tx_bytes += tx_bytes;
	stats->tx_packets++;
}

static int aic_mcan_read_txe(struct aic_mcan_dev *cdev, unsigned int ele_base)
{
	struct id_and_dlc txe;
	unsigned int tx_bytes;
	u32 timestamp = 0;
	int err = 0;

	err = aic_mcan_fifo_read(cdev, ele_base, &txe, 2);
	if (err) {
		netdev_err(cdev->net, "TXE FIFO read returned %d\n", err);
		return err;
	}

	tx_bytes = FIELD_GET(TX_EVENT_DLC_MASK, txe.dlc);
	timestamp = aic_mcan_get_timestamp(cdev, &txe);

	if (txe.dlc & TX_EVENT_FDF)
		tx_bytes = can_fd_dlc2len(tx_bytes);
	else
		tx_bytes = can_cc_dlc2len(tx_bytes);

	netdev_dbg(cdev->net, "Tx Completed! marker: %ld, tx bytes: %d, timestamp: 0x%08x\n",
		   FIELD_GET(TX_EVENT_MM_MASK, txe.dlc), tx_bytes, timestamp);

	/* update stats */
	aic_mcan_tx_update_stats(cdev, tx_bytes, timestamp);

	return 0;
}

static void aic_mcan_txe_dma_callback(void *arg)
{
	struct aic_mcan_dev *cdev = (struct aic_mcan_dev *)arg;
	unsigned int base = 0;
	int err = 0;
	int i = 0;

	netdev_dbg(cdev->net, "Txe DMA callback\n");
	base = cdev->watermark_rx * RXF0_ELEMENT_SIZE;
	for (i = 0; i < cdev->watermark_txe; ++i) {
		err = aic_mcan_read_txe(cdev, base + i * TXE_DMA_BLOCK_SIZE);
		if (err) {
			netdev_err(cdev->net, "FIFO read failed\n");
			break;
		}
	}
}

static int aic_mcan_txe_active_dma(struct aic_mcan_dev *cdev)
{
	ssize_t len = cdev->watermark_txe * TXE_DMA_BLOCK_SIZE;
	struct dma_async_tx_descriptor *txdesc;
	struct device *dev = cdev->dev;
	unsigned int base = 0;
	int ret = 0;

	base = cdev->watermark_rx * RXF0_ELEMENT_SIZE;
	txdesc = dmaengine_prep_slave_single(cdev->chan_txe, cdev->dma_buf_rx_txe + base,
					     len, DMA_DEV_TO_MEM,
					     DMA_PREP_INTERRUPT | DMA_CTRL_ACK);
	if (!txdesc) {
		dev_err(dev, "Not able to get desc for DMA txe_xfer\n");
		return -EINVAL;
	}

	txdesc->callback = aic_mcan_txe_dma_callback;
	txdesc->callback_param = cdev;
	ret = dma_submit_error(dmaengine_submit(txdesc));
	if (ret) {
		dmaengine_terminate_sync(cdev->chan_txe);
		dev_err(dev, "DMA txe submit failed\n");
		return ret;
	}

	dma_async_issue_pending(cdev->chan_txe);
	return 0;
}

static int aic_mcan_echo_tx_event(struct net_device *dev)
{
	struct aic_mcan_dev *cdev = netdev_priv(dev);
	unsigned int ele_base = 0;
	u32 txe_count = 0;
	int ack_fgi = -1;
	u32 fgi = 0;
	int err = 0;
	u32 txefs;
	int i = 0;

	if (cdev->enable_dmu && !cdev->read_mram_only) {
		while (!aic_dmu_rx_fifo_empty(cdev, DMU_ELEMENT_TXE)) {
			err = aic_mcan_read_txe(cdev, MCAN_DMU_TXE_ELEMENT);
			if (err)
				break;
		}
	} else {
		/* read tx event fifo status */
		txefs = aic_mcan_read(cdev, M_CAN_TXEFS);

		/* Get Tx Event fifo element count */
		txe_count = FIELD_GET(TXEFS_EFFL_MASK, txefs);
		fgi = FIELD_GET(TXEFS_EFGI_MASK, txefs);

		/* Get and process all sent elements */
		for (i = 0; i < txe_count; i++) {
			ele_base = cdev->mcfg[MRAM_TXE].off + fgi * TXE_ELEMENT_SIZE;

			err = aic_mcan_read_txe(cdev, ele_base);
			if (err)
				break;

			ack_fgi = fgi;
			fgi = (++fgi >= cdev->mcfg[MRAM_TXE].num ? 0 : fgi);
		}

		if (ack_fgi != -1)
			aic_mcan_write(cdev, M_CAN_TXEFA, FIELD_PREP(TXEFA_EFAI_MASK,
				       ack_fgi));
	}

	return err;
}

static irqreturn_t aic_mcan_isr(int irq, void *dev_id)
{
	struct net_device *dev = (struct net_device *)dev_id;
	struct aic_mcan_dev *cdev = netdev_priv(dev);
	bool sched_napi = false;
	u32 ir;

	if (pm_runtime_suspended(cdev->dev))
		return IRQ_NONE;
	ir = aic_mcan_read(cdev, M_CAN_IR);
	if (!ir)
		return IRQ_NONE;

	/* ACK all irqs */
	aic_mcan_write(cdev, M_CAN_IR, ir);

	if (cdev->ops->clear_interrupts)
		cdev->ops->clear_interrupts(cdev);

	if (ir & IR_ERR_ALL_30X)
		aic_mcan_handle_all_errors(dev, ir);

	cdev->irqstatus = ir;
	/* schedule NAPI in case of
	 * - rx IRQ
	 * - txe IRQ
	 */
	if (ir & IR_RF0W) {
		aic_mcan_disable_all_int(cdev);
		if (cdev->enable_dma)
			aic_mcan_rx_active_dma(cdev);
		else
			sched_napi = true;
	}

	if (ir & IR_TEFW) {
		/* New TX FIFO Element arrived */
		if (cdev->enable_dma)
			aic_mcan_txe_active_dma(cdev);
		else
			sched_napi = true;

		if (!cdev->enable_dma && netif_queue_stopped(dev) &&
		    !aic_mcan_tx_fifo_full(cdev))
			netif_wake_queue(dev);
	}

	if (sched_napi)
		napi_schedule(&cdev->napi);

	return IRQ_HANDLED;
}

static const struct can_bittiming_const aic_mcan_bt_const_30x = {
	.name = KBUILD_MODNAME,
	.tseg1_min = 2,		/* Time segment 1 = prop_seg + phase_seg1 */
	.tseg1_max = 64,
	.tseg2_min = 1,		/* Time segment 2 = phase_seg2 */
	.tseg2_max = 16,
	.sjw_max = 16,
	.brp_min = 1,
	.brp_max = 1024,
	.brp_inc = 1,
};

static const struct can_bittiming_const aic_mcan_data_bt_const_30x = {
	.name = KBUILD_MODNAME,
	.tseg1_min = 2,		/* Time segment 1 = prop_seg + phase_seg1 */
	.tseg1_max = 16,
	.tseg2_min = 1,		/* Time segment 2 = phase_seg2 */
	.tseg2_max = 8,
	.sjw_max = 4,
	.brp_min = 1,
	.brp_max = 32,
	.brp_inc = 1,
};

static const struct can_bittiming_const aic_mcan_bt_const_31x = {
	.name = KBUILD_MODNAME,
	.tseg1_min = 2,		/* Time segment 1 = prop_seg + phase_seg1 */
	.tseg1_max = 256,
	.tseg2_min = 2,		/* Time segment 2 = phase_seg2 */
	.tseg2_max = 128,
	.sjw_max = 128,
	.brp_min = 1,
	.brp_max = 512,
	.brp_inc = 1,
};

static const struct can_bittiming_const aic_mcan_data_bt_const_31x = {
	.name = KBUILD_MODNAME,
	.tseg1_min = 1,		/* Time segment 1 = prop_seg + phase_seg1 */
	.tseg1_max = 32,
	.tseg2_min = 1,		/* Time segment 2 = phase_seg2 */
	.tseg2_max = 16,
	.sjw_max = 16,
	.brp_min = 1,
	.brp_max = 32,
	.brp_inc = 1,
};

static int aic_mcan_set_bittiming(struct net_device *dev)
{
	struct aic_mcan_dev *cdev = netdev_priv(dev);
	const struct can_bittiming *bt = &cdev->can.bittiming;
	const struct can_bittiming *dbt = &cdev->can.data_bittiming;
	u16 brp, sjw, tseg1, tseg2;
	u32 reg_btp;

	brp = bt->brp - 1;
	sjw = bt->sjw - 1;
	tseg1 = bt->prop_seg + bt->phase_seg1 - 1;
	tseg2 = bt->phase_seg2 - 1;
	reg_btp = FIELD_PREP(NBTP_NBRP_MASK, brp) |
		  FIELD_PREP(NBTP_NSJW_MASK, sjw) |
		  FIELD_PREP(NBTP_NTSEG1_MASK, tseg1) |
		  FIELD_PREP(NBTP_NTSEG2_MASK, tseg2);
	aic_mcan_write(cdev, M_CAN_NBTP, reg_btp);

	if (cdev->can.ctrlmode & CAN_CTRLMODE_FD) {
		reg_btp = 0;
		brp = dbt->brp - 1;
		sjw = dbt->sjw - 1;
		tseg1 = dbt->prop_seg + dbt->phase_seg1 - 1;
		tseg2 = dbt->phase_seg2 - 1;

		/* TDC is only needed for bitrates beyond 2.5 MBit/s.
		 * This is mentioned in the "Bit Time Requirements for CAN FD"
		 * paper presented at the International CAN Conference 2013
		 */
		if (dbt->bitrate > 2500000) {
			u32 tdco, ssp;

			/* Use the same value of secondary sampling point
			 * as the data sampling point
			 */
			ssp = dbt->sample_point;

			/* Equation based on Bosch's M_CAN User Manual's
			 * Transmitter Delay Compensation Section
			 */
			tdco = (cdev->can.clock.freq / 1000) *
				ssp / dbt->bitrate;

			/* Max valid TDCO value is 127 */
			if (tdco > 127) {
				netdev_warn(dev, "TDCO value of %u is beyond maximum. Using maximum possible value\n",
					    tdco);
				tdco = 127;
			}

			reg_btp |= DBTP_TDC;
			aic_mcan_write(cdev, M_CAN_TDCR,
				       FIELD_PREP(TDCR_TDCO_MASK, tdco));
		}

		reg_btp |= FIELD_PREP(DBTP_DBRP_MASK, brp) |
			FIELD_PREP(DBTP_DSJW_MASK, sjw) |
			FIELD_PREP(DBTP_DTSEG1_MASK, tseg1) |
			FIELD_PREP(DBTP_DTSEG2_MASK, tseg2);

		aic_mcan_write(cdev, M_CAN_DBTP, reg_btp);
	}

	return 0;
}

/* Configure M_CAN chip:
 * - set rx buffer/fifo element size
 * - configure rx fifo
 * - accept non-matching frame into fifo 0
 * - configure tx buffer
 *		- >= v3.1.x: TX FIFO is used
 * - configure mode
 * - setup bittiming
 * - configure timestamp generation
 */
static int aic_mcan_chip_config(struct net_device *dev)
{
	struct aic_mcan_dev *cdev = netdev_priv(dev);
	u32 interrupts = IR_ALL_INT;
	u32 cccr, test;

	/* Disable unused interrupts */
	interrupts &= ~(IR_ARA | IR_ELO | IR_DRX | IR_TEFF | IR_TEFN | IR_TFE |
			IR_TCF | IR_HPM | IR_RF1F | IR_RF1W | IR_RF1N |
			IR_RF0F | IR_RF0N | IR_TSW);

	aic_mcan_config_enable(cdev, true);

	if (cdev->enable_dmu) {
		aic_mcan_write(cdev, MCAN_DMU_REG_IE, MCAN_DMU_IE_ALL);
		aic_dmu_enable(cdev, true);
	}

	/* Accept/Reject non-matching frames */
	if (cdev->accept_non_match)
		aic_mcan_write(cdev, M_CAN_GFC, 0x00);
	else
		aic_mcan_write(cdev, M_CAN_GFC, 0x28);

	/* Setup RX filters */
	aic_mcan_setup_filter(cdev);

	aic_mcan_tsu_enable(cdev, cdev->enable_tsu);
	aic_tsu_config(cdev, cdev->enable_tsu,
		       cdev->tsu_tb_counter,
		       cdev->tsu_ts_cap_pos, 0x01);

	if (cdev->enable_dma)
		aic_dmu_enable_dma(cdev, true);

	/* RX Buffer/FIFO Element Size 64 bytes data field */
	aic_mcan_write(cdev, M_CAN_RXESC,
		       FIELD_PREP(RXESC_RBDS_MASK, RXESC_64B) |
		       FIELD_PREP(RXESC_F1DS_MASK, RXESC_64B) |
		       FIELD_PREP(RXESC_F0DS_MASK, RXESC_64B));

	/* TX FIFO is used for newer IP Core versions */
	aic_mcan_write(cdev, M_CAN_TXBC,
		       FIELD_PREP(TXBC_TFQS_MASK,
				  cdev->mcfg[MRAM_TXB].num) |
		       cdev->mcfg[MRAM_TXB].off);

	/* support 64 bytes payload */
	aic_mcan_write(cdev, M_CAN_TXESC,
		       FIELD_PREP(TXESC_TBDS_MASK, TXESC_TBDS_64B));

	/* Full TX Event FIFO is used */
	aic_mcan_write(cdev, M_CAN_TXEFC,
		       FIELD_PREP(TXEFC_EFWM_MASK,
				  cdev->watermark_txe) |
		       FIELD_PREP(TXEFC_EFS_MASK,
				  cdev->mcfg[MRAM_TXE].num) |
		       cdev->mcfg[MRAM_TXE].off);

	/* rx fifo configuration, blocking mode, fifo size 1 */
	aic_mcan_write(cdev, M_CAN_RXF0C,
		       FIELD_PREP(RXFC_FWM_MASK, cdev->watermark_rx) |
		       FIELD_PREP(RXFC_FS_MASK, cdev->mcfg[MRAM_RXF0].num) |
		       cdev->mcfg[MRAM_RXF0].off);

	aic_mcan_write(cdev, M_CAN_RXF1C,
		       FIELD_PREP(RXFC_FS_MASK, cdev->mcfg[MRAM_RXF1].num) |
		       cdev->mcfg[MRAM_RXF1].off);

	cccr = aic_mcan_read(cdev, M_CAN_CCCR);
	test = aic_mcan_read(cdev, M_CAN_TEST);
	test &= ~TEST_LBCK;

	/* Version 3.1.x or 3.2.x */
	cccr &= ~(CCCR_TEST | CCCR_MON | CCCR_BRSE | CCCR_FDOE |
			CCCR_NISO | CCCR_DAR);

	/* Only 3.2.x has NISO Bit implemented */
	if (cdev->can.ctrlmode & CAN_CTRLMODE_FD_NON_ISO)
		cccr |= CCCR_NISO;

	if (cdev->can.ctrlmode & CAN_CTRLMODE_FD)
		cccr |= (CCCR_BRSE | CCCR_FDOE);

	/* Loopback Mode */
	if (cdev->can.ctrlmode & CAN_CTRLMODE_LOOPBACK) {
		cccr |= CCCR_TEST | CCCR_MON;
		test |= TEST_LBCK;
	}

	/* Enable Monitoring (all versions) */
	if (cdev->can.ctrlmode & CAN_CTRLMODE_LISTENONLY)
		cccr |= CCCR_MON;

	/* Disable Auto Retransmission (all versions) */
	if (cdev->can.ctrlmode & CAN_CTRLMODE_ONE_SHOT)
		cccr |= CCCR_DAR;

	/* Write config */
	aic_mcan_write(cdev, M_CAN_CCCR, cccr);
	aic_mcan_write(cdev, M_CAN_TEST, test);

	/* Enable interrupts */
	if (!(cdev->can.ctrlmode & CAN_CTRLMODE_BERR_REPORTING)) {
		interrupts &= ~(IR_ERR_LEC_31X);
	}
	aic_mcan_write(cdev, M_CAN_IE, interrupts);

	/* route all interrupts to INT0 */
	aic_mcan_write(cdev, M_CAN_ILS, ILS_ALL_INT0);

	/* set bittiming params */
	aic_mcan_set_bittiming(dev);

	/* enable internal timestamp generation, with a prescaler of 16. The
	 * prescaler is applied to the nominal bit timing
	 */
	aic_mcan_write(cdev, M_CAN_TSCC,
		       FIELD_PREP(TSCC_TCP_MASK, TSCC_TCP_MAX) |
		       FIELD_PREP(TSCC_TSS_MASK, TSCC_TSS_INTERNAL));

	aic_mcan_config_enable(cdev, false);

	if (cdev->ops->init)
		cdev->ops->init(cdev);

	return 0;
}

static int aic_mcan_start(struct net_device *dev)
{
	struct aic_mcan_dev *cdev = netdev_priv(dev);
	int ret;

	/* basic m_can configuration */
	ret = aic_mcan_chip_config(dev);
	if (ret)
		return ret;

	cdev->can.state = CAN_STATE_ERROR_ACTIVE;

	aic_mcan_enable_all_int(cdev);

	return 0;
}

static int aic_mcan_set_mode(struct net_device *dev, enum can_mode mode)
{
	switch (mode) {
	case CAN_MODE_START:
		aic_mcan_clean(dev);
		aic_mcan_start(dev);
		netif_wake_queue(dev);
		break;
	default:
		return -EOPNOTSUPP;
	}

	return 0;
}

/* Checks core release number of M_CAN
 * returns 0 if an unsupported device is detected
 * else it returns the release and step coded as:
 * return value = 10 * <release> + 1 * <step>
 */
static int aic_mcan_check_core_release(struct aic_mcan_dev *cdev)
{
	u32 crel_reg;
	u8 rel;
	u8 step;
	int res;

	/* Read Core Release Version and split into version number
	 * Example: Version 3.2.1 => rel = 3; step = 2; substep = 1;
	 */
	crel_reg = aic_mcan_read(cdev, M_CAN_CREL);
	rel = (u8)FIELD_GET(CREL_REL_MASK, crel_reg);
	step = (u8)FIELD_GET(CREL_STEP_MASK, crel_reg);

	if (rel == 3) {
		/* M_CAN v3.x.y: create return value */
		res = 30 + step;
	} else {
		/* Unsupported M_CAN version */
		res = 0;
	}

	return res;
}

/* Selectable Non ISO support only in version 3.2.x
 * This function checks if the bit is writable.
 */
static bool aic_mcan_niso_supported(struct aic_mcan_dev *cdev)
{
	u32 cccr_reg, cccr_poll = 0;
	int niso_timeout = -ETIMEDOUT;
	int i;

	aic_mcan_config_enable(cdev, true);
	cccr_reg = aic_mcan_read(cdev, M_CAN_CCCR);
	cccr_reg |= CCCR_NISO;
	aic_mcan_write(cdev, M_CAN_CCCR, cccr_reg);

	for (i = 0; i <= 10; i++) {
		cccr_poll = aic_mcan_read(cdev, M_CAN_CCCR);
		if (cccr_poll == cccr_reg) {
			niso_timeout = 0;
			break;
		}

		usleep_range(1, 5);
	}

	/* Clear NISO */
	cccr_reg &= ~(CCCR_NISO);
	aic_mcan_write(cdev, M_CAN_CCCR, cccr_reg);

	aic_mcan_config_enable(cdev, false);

	/* return false if time out (-ETIMEDOUT), else return true */
	return !niso_timeout;
}

static int aic_mcan_dev_setup(struct aic_mcan_dev *cdev)
{
	struct net_device *dev = cdev->net;
	int version, err;

	version = aic_mcan_check_core_release(cdev);
	/* return if unsupported version */
	if (!version) {
		dev_err(cdev->dev, "Unsupported version number: %2d",
			version);
		return -EINVAL;
	}

	netif_napi_add(dev, &cdev->napi, aic_mcan_poll);

	/* Shared properties of all M_CAN versions */
	cdev->version = version;
	cdev->can.do_set_mode = aic_mcan_set_mode;
	cdev->can.do_get_berr_counter = aic_mcan_get_berr_cnt;

	/* Set M_CAN supported operations */
	cdev->can.ctrlmode_supported = CAN_CTRLMODE_LOOPBACK |
		CAN_CTRLMODE_LISTENONLY |
		CAN_CTRLMODE_BERR_REPORTING |
		CAN_CTRLMODE_FD |
		CAN_CTRLMODE_ONE_SHOT;

	/* Set properties depending on M_CAN version */
	switch (cdev->version) {
	case 30:
		/* CAN_CTRLMODE_FD_NON_ISO is fixed with M_CAN IP v3.0.x */
		err = can_set_static_ctrlmode(dev, CAN_CTRLMODE_FD_NON_ISO);
		if (err)
			return err;
		cdev->can.bittiming_const = &aic_mcan_bt_const_30x;
		cdev->can.data_bittiming_const = &aic_mcan_data_bt_const_30x;
		break;
	case 31:
		/* CAN_CTRLMODE_FD_NON_ISO is fixed with M_CAN IP v3.1.x */
		err = can_set_static_ctrlmode(dev, CAN_CTRLMODE_FD_NON_ISO);
		if (err)
			return err;
		cdev->can.bittiming_const = &aic_mcan_bt_const_31x;
		cdev->can.data_bittiming_const = &aic_mcan_data_bt_const_31x;
		break;
	case 32:
	case 33:
		/* Support both MCAN version v3.2.x and v3.3.0 */
		cdev->can.bittiming_const = &aic_mcan_bt_const_31x;
		cdev->can.data_bittiming_const = &aic_mcan_data_bt_const_31x;

		cdev->can.ctrlmode_supported |=
			(aic_mcan_niso_supported(cdev) ?
			 CAN_CTRLMODE_FD_NON_ISO : 0);
		break;
	default:
		dev_err(cdev->dev, "Unsupported version number: %2d",
			cdev->version);
		return -EINVAL;
	}

	if (cdev->ops->init)
		cdev->ops->init(cdev);

	return 0;
}

static void aic_mcan_stop(struct net_device *dev)
{
	struct aic_mcan_dev *cdev = netdev_priv(dev);

	/* disable all interrupts */
	aic_mcan_disable_all_int(cdev);

	/* Set init mode to disengage from the network */
	aic_mcan_config_enable(cdev, true);

	/* set the state as STOPPED */
	cdev->can.state = CAN_STATE_STOPPED;
	if (cdev->enable_dmu)
		aic_dmu_enable(cdev, false);

	if (cdev->enable_dma) {
		dmaengine_terminate_sync(cdev->chan_txe);
		dmaengine_terminate_sync(cdev->chan_rx);
		dmaengine_terminate_sync(cdev->chan_tx);
		aic_dmu_enable_dma(cdev, false);
	}
}

static int aic_mcan_close(struct net_device *dev)
{
	struct aic_mcan_dev *cdev = netdev_priv(dev);

	cdev->read_mram_only = true;
	if (cdev->watermark_rx > 1)
		aic_mcan_do_rx_poll(cdev->net, cdev->watermark_rx);
	if (cdev->watermark_txe > 1)
		aic_mcan_echo_tx_event(cdev->net);
	cdev->read_mram_only = false;

	netif_stop_queue(dev);
	napi_disable(&cdev->napi);

	aic_mcan_stop(dev);
	aic_mcan_clk_stop(cdev);
	free_irq(dev->irq, dev);

	close_candev(dev);
	cdev->opened = false;
	return 0;
}

static void aic_mcan_tx_dma_callback(void *arg)
{
	struct aic_mcan_dev *cdev = (struct aic_mcan_dev *)arg;

	netdev_dbg(cdev->net, "Tx DMA callback\n");
	netif_wake_queue(cdev->net);
}

static int aic_mcan_tx_active_dma(struct aic_mcan_dev *cdev, int len)
{
	struct dma_async_tx_descriptor *txdesc;
	struct dma_slave_config dma_config;
	struct aic_mcan_plat_priv *priv;
	struct device *dev = cdev->dev;
	int ret = 0;

	priv = cdev_to_priv(cdev);
	memset(&dma_config, 0, sizeof(dma_config));
	dma_config.dst_addr = priv->reg_res->start + MCAN_DMU_TX_ELEMENT;
	dma_config.dst_addr_width = DMA_SLAVE_BUSWIDTH_4_BYTES;
	dma_config.dst_maxburst = len / 4;
	dma_config.direction = DMA_MEM_TO_DEV;

	ret = dmaengine_slave_config(cdev->chan_tx, &dma_config);
	if (ret < 0) {
		dev_err(dev, "Failed to configure tx DMA channel (%d)\n", ret);
		return ret;
	}

	txdesc = dmaengine_prep_slave_single(cdev->chan_tx, cdev->dma_buf_tx,
					     len, DMA_MEM_TO_DEV,
					     DMA_PREP_INTERRUPT | DMA_CTRL_ACK);
	if (!txdesc) {
		dev_err(dev, "Not able to get desc for DMA tx_xfer\n");
		return -EINVAL;
	}

	txdesc->callback = aic_mcan_tx_dma_callback;
	txdesc->callback_param = cdev;
	ret = dma_submit_error(dmaengine_submit(txdesc));
	if (ret) {
		dmaengine_terminate_sync(cdev->chan_tx);
		dev_err(dev, "DMA tx submit failed\n");
		return ret;
	}

	dma_async_issue_pending(cdev->chan_tx);
	return 0;
}

static netdev_tx_t aic_mcan_tx_handler(struct aic_mcan_dev *cdev)
{
	struct canfd_frame *cf = (struct canfd_frame *)cdev->tx_skb->data;
	struct net_device *dev = cdev->net;
	struct sk_buff *skb = cdev->tx_skb;
	struct id_and_dlc fifo_header;
	u32 ele_base;
	u32 fdflags;
	int putidx;
	u32 txfqs;
	u32 tsce;
	int err;

	cdev->tx_skb = NULL;
	tsce = 0;

	/* Generate ID field for TX buffer Element */
	/* Common to all supported M_CAN versions */
	if (cf->can_id & CAN_EFF_FLAG) {
		fifo_header.id = cf->can_id & CAN_EFF_MASK;
		fifo_header.id |= TX_BUF_XTD;
	} else {
		fifo_header.id = ((cf->can_id & CAN_SFF_MASK) << 18);
	}

	if (cf->can_id & CAN_RTR_FLAG)
		fifo_header.id |= TX_BUF_RTR;

	txfqs = aic_mcan_read(cdev, M_CAN_TXFQS);

	/* Check if FIFO full */
	if (aic_mcan_tx_fifo_full(cdev)) {
		/* This shouldn't happen */
		netif_stop_queue(dev);
		netdev_warn(dev,
			    "TX queue active although FIFO is full.");

		return NETDEV_TX_BUSY;
	}

	/* get put index for frame */
	putidx = FIELD_GET(TXFQS_TFQPI_MASK, txfqs);

	/* Construct DLC Field, with CAN-FD configuration.
	 * Use the put index of the fifo as the message marker.
	 */

	/* get CAN FD configuration of frame */
	fdflags = 0;
	if (can_is_canfd_skb(skb)) {
		fdflags |= TX_BUF_FDF;
		if (cf->flags & CANFD_BRS)
			fdflags |= TX_BUF_BRS;
	}
	if (cdev->enable_tsu)
		tsce |= TX_BUF_TSCE;

	fifo_header.dlc = FIELD_PREP(TX_BUF_MM_MASK, putidx) |
		FIELD_PREP(TX_BUF_DLC_MASK, can_fd_len2dlc(cf->len)) |
		fdflags | TX_BUF_EFC | tsce;

	if (cdev->enable_dma)
		ele_base = 0;
	else if (cdev->enable_dmu)
		ele_base = MCAN_DMU_TX_ELEMENT;
	else
		ele_base = cdev->mcfg[MRAM_TXB].off + putidx * TXB_ELEMENT_SIZE;

	err = aic_mcan_fifo_write(cdev,
				  ele_base + M_CAN_FIFO_ID,
				  &fifo_header, 2);
	if (err)
		goto out_fail;

	// ignore data len when sending RTR frame
	if (cf->can_id & CAN_RTR_FLAG)
		cf->len = 0;

	err = aic_mcan_fifo_write(cdev,
				  ele_base + M_CAN_FIFO_DATA,
				  cf->data, DIV_ROUND_UP(cf->len, 4));
	if (err)
		goto out_fail;

	/* Enable TX FIFO element to start transfer  */
	if (!cdev->enable_dmu)
		aic_mcan_write(cdev, M_CAN_TXBAR, (1 << putidx));

	if (cdev->enable_dma) {
		/* Stop the queue *before* arming the transfer: the DMA
		 * completion callback wakes the queue, so it must never be
		 * able to run before netif_stop_queue(). Otherwise the
		 * wakeup is a no-op, the queue stays stopped with nothing
		 * left to wake it (IR_TEFW can only fire once the TX event
		 * FIFO reaches its watermark again), and the qdisc fills up
		 * until sendto() returns -ENOBUFS.
		 */
		netif_stop_queue(dev);

		err = aic_mcan_tx_active_dma(cdev, (2 + DIV_ROUND_UP(cf->len, 4)) * 4);
		if (err) {
			netif_wake_queue(dev);
			netdev_err(dev, "FIFO write returned %d\n", err);
			goto out_fail;
		}
	} else if (aic_mcan_tx_fifo_full(cdev)) {
		/* stop network queue if fifo full */
		netif_stop_queue(dev);
	}

	consume_skb(skb);

	return NETDEV_TX_OK;

out_fail:
	netdev_err(dev, "FIFO write returned %d\n", err);
	aic_mcan_disable_all_int(cdev);
	return NETDEV_TX_BUSY;
}

static netdev_tx_t aic_mcan_start_xmit(struct sk_buff *skb,
				    struct net_device *dev)
{
	struct aic_mcan_dev *cdev = netdev_priv(dev);

	if (can_dev_dropped_skb(dev, skb))
		return NETDEV_TX_OK;

	cdev->tx_skb = skb;
	return aic_mcan_tx_handler(cdev);
}

static int aic_mcan_open(struct net_device *dev)
{
	struct aic_mcan_dev *cdev = netdev_priv(dev);
	int err;

	err = aic_mcan_clk_start(cdev);
	if (err)
		return err;

	/* open the can device */
	err = open_candev(dev);
	if (err) {
		netdev_err(dev, "failed to open can device\n");
		goto exit_disable_clks;
	}

	/* register interrupt handler */
	err = request_irq(dev->irq, aic_mcan_isr, IRQF_SHARED, dev->name, dev);
	if (err < 0) {
		netdev_err(dev, "failed to request interrupt\n");
		goto exit_close_candev;
	}

	/* start the m_can controller */
	err = aic_mcan_start(dev);
	if (err)
		goto exit_irq_fail;

	napi_enable(&cdev->napi);
	netif_start_queue(dev);
	cdev->opened = true;

	return 0;

exit_irq_fail:
	free_irq(dev->irq, dev);
exit_close_candev:
	close_candev(dev);
exit_disable_clks:
	aic_mcan_clk_stop(cdev);
	return err;
}

static const struct net_device_ops aic_mcan_netdev_ops = {
	.ndo_open = aic_mcan_open,
	.ndo_stop = aic_mcan_close,
	.ndo_start_xmit = aic_mcan_start_xmit,
	.ndo_change_mtu = can_change_mtu,
};

static const struct ethtool_ops aic_mcan_ethtool_ops = {
	.get_ts_info = ethtool_op_get_ts_info,
};

static int register_aic_mcan_dev(struct net_device *dev)
{
	dev->flags |= IFF_ECHO; /* we support local echo */
	dev->netdev_ops = &aic_mcan_netdev_ops;
	dev->ethtool_ops = &aic_mcan_ethtool_ops;

	return register_candev(dev);
}

int aic_mcan_check_mram_cfg(struct aic_mcan_dev *cdev, u32 mram_max_size)
{
	u32 total_size;

	total_size = cdev->mcfg[MRAM_TXB].off - cdev->mcfg[MRAM_SIDF].off +
			cdev->mcfg[MRAM_TXB].num * TXB_ELEMENT_SIZE;
	if (total_size > mram_max_size) {
		dev_err(cdev->dev, "Total size of mram config(%u) exceeds mram(%u)\n",
			total_size, mram_max_size);
		return -EINVAL;
	}

	return 0;
}
EXPORT_SYMBOL_GPL(aic_mcan_check_mram_cfg);

static void aic_mcan_of_parse_mram(struct aic_mcan_dev *cdev,
				   const u32 *mram_config_vals)
{
	cdev->mcfg[MRAM_SIDF].off = mram_config_vals[0];
	cdev->mcfg[MRAM_SIDF].num = mram_config_vals[1];
	cdev->mcfg[MRAM_XIDF].off = cdev->mcfg[MRAM_SIDF].off +
		cdev->mcfg[MRAM_SIDF].num * SIDF_ELEMENT_SIZE;
	cdev->mcfg[MRAM_XIDF].num = mram_config_vals[2];
	cdev->mcfg[MRAM_RXF0].off = cdev->mcfg[MRAM_XIDF].off +
		cdev->mcfg[MRAM_XIDF].num * XIDF_ELEMENT_SIZE;
	cdev->mcfg[MRAM_RXF0].num = mram_config_vals[3] &
		FIELD_MAX(RXFC_FS_MASK);
	cdev->mcfg[MRAM_RXF1].off = cdev->mcfg[MRAM_RXF0].off +
		cdev->mcfg[MRAM_RXF0].num * RXF0_ELEMENT_SIZE;
	cdev->mcfg[MRAM_RXF1].num = mram_config_vals[4] &
		FIELD_MAX(RXFC_FS_MASK);
	cdev->mcfg[MRAM_RXB].off = cdev->mcfg[MRAM_RXF1].off +
		cdev->mcfg[MRAM_RXF1].num * RXF1_ELEMENT_SIZE;
	cdev->mcfg[MRAM_RXB].num = mram_config_vals[5];
	cdev->mcfg[MRAM_TXE].off = cdev->mcfg[MRAM_RXB].off +
		cdev->mcfg[MRAM_RXB].num * RXB_ELEMENT_SIZE;
	cdev->mcfg[MRAM_TXE].num = mram_config_vals[6];
	cdev->mcfg[MRAM_TXB].off = cdev->mcfg[MRAM_TXE].off +
		cdev->mcfg[MRAM_TXE].num * TXE_ELEMENT_SIZE;
	cdev->mcfg[MRAM_TXB].num = mram_config_vals[7] &
		FIELD_MAX(TXBC_NDTB_MASK);

	dev_dbg(cdev->dev,
		"sidf 0x%x %d xidf 0x%x %d rxf0 0x%x %d rxf1 0x%x %d rxb 0x%x %d txe 0x%x %d txb 0x%x %d\n",
		cdev->mcfg[MRAM_SIDF].off, cdev->mcfg[MRAM_SIDF].num,
		cdev->mcfg[MRAM_XIDF].off, cdev->mcfg[MRAM_XIDF].num,
		cdev->mcfg[MRAM_RXF0].off, cdev->mcfg[MRAM_RXF0].num,
		cdev->mcfg[MRAM_RXF1].off, cdev->mcfg[MRAM_RXF1].num,
		cdev->mcfg[MRAM_RXB].off, cdev->mcfg[MRAM_RXB].num,
		cdev->mcfg[MRAM_TXE].off, cdev->mcfg[MRAM_TXE].num,
		cdev->mcfg[MRAM_TXB].off, cdev->mcfg[MRAM_TXB].num);
}

int aic_mcan_init_ram(struct aic_mcan_dev *cdev)
{
	int end, i, start;
	int err = 0;
	int init_val = 0x00;

	/* initialize the entire Message RAM in use to avoid possible
	 * ECC/parity checksum errors when reading an uninitialized buffer
	 */
	start = cdev->mcfg[MRAM_SIDF].off;
	end = cdev->mcfg[MRAM_TXB].off +
		cdev->mcfg[MRAM_TXB].num * TXB_ELEMENT_SIZE;

	for (i = start; i < end; i += 4) {
		err = aic_mcan_write_mram(cdev, i, &init_val, 1);
		if (err)
			break;
	}

	return err;
}
EXPORT_SYMBOL_GPL(aic_mcan_init_ram);

int aic_mcan_get_clocks(struct aic_mcan_dev *cdev)
{
	int ret = 0;

	cdev->cclk = devm_clk_get(cdev->dev, "cclk");

	if (IS_ERR(cdev->cclk)) {
		dev_err(cdev->dev, "no clock found\n");
		ret = -ENODEV;
	}
	clk_set_rate(cdev->cclk, 40000000);

	return ret;
}
EXPORT_SYMBOL_GPL(aic_mcan_get_clocks);

struct aic_mcan_dev *aic_mcan_allocate_dev(struct device *dev,
					   int sizeof_priv)
{
	struct aic_mcan_dev *class_dev = NULL;
	u32 mram_config_vals[MRAM_CFG_LEN];
	struct net_device *net_dev;
	int ret;

	ret = fwnode_property_read_u32_array(dev_fwnode(dev),
					     "bosch,mram-cfg",
					     mram_config_vals,
					     sizeof(mram_config_vals) / 4);
	if (ret) {
		dev_err(dev, "Could not get Message RAM configuration.");
		goto out;
	}

	/* allocate the m_can device */
	net_dev = alloc_candev(sizeof_priv, 1);
	if (!net_dev) {
		dev_err(dev, "Failed to allocate CAN device");
		goto out;
	}

	class_dev = netdev_priv(net_dev);
	class_dev->net = net_dev;
	class_dev->dev = dev;
	SET_NETDEV_DEV(net_dev, dev);

	aic_mcan_of_parse_mram(class_dev, mram_config_vals);

	class_dev->opened = false;
	class_dev->enable_dmu = 0;
	class_dev->enable_tsu = 0;
	class_dev->read_mram_only = false;

	class_dev->accept_non_match = true;
	class_dev->std_filter_cnt = 0;
	class_dev->ext_filter_cnt = 0;

	class_dev->watermark_rx = (class_dev->mcfg[MRAM_RXF0].num + 1) / 2;
	class_dev->watermark_txe = (class_dev->mcfg[MRAM_TXE].num + 1) / 2;
out:
	return class_dev;
}
EXPORT_SYMBOL_GPL(aic_mcan_allocate_dev);

void aic_mcan_free_dev(struct net_device *net)
{
	free_candev(net);
}
EXPORT_SYMBOL_GPL(aic_mcan_free_dev);

int aic_mcan_register(struct aic_mcan_dev *cdev)
{
	int ret;
	int err;

	err = aic_mcan_init_ram(cdev);
	if (err) {
		dev_err(cdev->dev, "Message RAM configuration failed\n");
		return err;
	}

	if (cdev->pm_clock_support) {
		ret = aic_mcan_clk_start(cdev);
		if (ret)
			return ret;
	}

	ret = aic_mcan_dev_setup(cdev);
	if (ret)
		goto clk_disable;

	ret = register_aic_mcan_dev(cdev->net);
	if (ret) {
		dev_err(cdev->dev, "registering %s failed (err=%d)\n",
			cdev->net->name, ret);
		goto clk_disable;
	}

	of_can_transceiver(cdev->net);

	dev_info(cdev->dev, "%s device registered (irq=%d, version=%d)\n",
		 KBUILD_MODNAME, cdev->net->irq, cdev->version);

	/* Probe finished
	 * Stop clocks. They will be reactivated once the M_CAN device is opened
	 */
	aic_mcan_clk_stop(cdev);

	return 0;

clk_disable:
	aic_mcan_clk_stop(cdev);

	return ret;
}
EXPORT_SYMBOL_GPL(aic_mcan_register);

void aic_mcan_unregister(struct aic_mcan_dev *cdev)
{
	unregister_candev(cdev->net);
}
EXPORT_SYMBOL_GPL(aic_mcan_unregister);

int aic_mcan_suspend(struct device *dev)
{
	struct aic_mcan_dev *cdev = dev_get_drvdata(dev);
	struct net_device *ndev = cdev->net;

	if (netif_running(ndev)) {
		netif_stop_queue(ndev);
		netif_device_detach(ndev);
		aic_mcan_stop(ndev);
		aic_mcan_clk_stop(cdev);
	}

	pinctrl_pm_select_sleep_state(dev);

	cdev->can.state = CAN_STATE_SLEEPING;

	return 0;
}
EXPORT_SYMBOL_GPL(aic_mcan_suspend);

int aic_mcan_resume(struct device *dev)
{
	struct aic_mcan_dev *cdev = dev_get_drvdata(dev);
	struct net_device *ndev = cdev->net;

	pinctrl_pm_select_default_state(dev);

	cdev->can.state = CAN_STATE_ERROR_ACTIVE;

	if (netif_running(ndev)) {
		int ret;

		ret = aic_mcan_clk_start(cdev);
		if (ret)
			return ret;
		ret  = aic_mcan_start(ndev);
		if (ret) {
			aic_mcan_clk_stop(cdev);

			return ret;
		}

		netif_device_attach(ndev);
		netif_start_queue(ndev);
	}

	return 0;
}
EXPORT_SYMBOL_GPL(aic_mcan_resume);

MODULE_AUTHOR("Deqiang Lin <deqiang.lin@artinchip.com>");
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("CAN bus driver for Bosch M_CAN controller in ArtInChip SoC");
