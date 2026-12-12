/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Define the register and struct for ArtInChip DSI controller.
 *
 * Copyright (C) 2020-2025 ArtInChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#ifndef _ARTINCHIP_DSI_RX_H_
#define _ARTINCHIP_DSI_RX_H_

#include <linux/phy/phy-mipi-dphy.h>
#include <linux/phy/phy.h>
#include <linux/regmap.h>

#include <media/media-device.h>
#include <media/v4l2-async.h>
#include <media/v4l2-dev.h>
#include <media/v4l2-device.h>
#include <media/v4l2-fwnode.h>
#include <media/videobuf2-core.h>
#include <media/videobuf2-v4l2.h>

#include <video/mipi_display.h>

#define AIC_DSI_NAME		"aic-dsi-rx"

/*
 * SYSCFG MIPI_DPHY_CFG register: selects the owner of MIPI D-PHY.
 * bit0  MIPI_DPHY0_SEL: 0 - MIPI_DSI_TX0, 1 - MIPI_CSI
 * bit16 MIPI_DPHY1_SEL: 0 - MIPI_DSI_TX1, 1 - MIPI_DSI_RX
 */
#define SYSCFG_MIPI_DPHY_CFG	0x444
#define MIPI_DPHY1_SEL		BIT(16)

#define DSI_MAX_BUF		3
#define DSI_MAX_PLANE		2
#define DSI_VC_NUM		4
#define DSI_MAX_HEIGHT		4096U
#define DSI_MAX_WIDTH		4096U
#define DSI_MAX_LANE_NUM	4

enum dsi_output_fmt {
	DSI_OUT_NV12_NV16 = 0,
	DSI_OUT_NV21_NV61,
	DSI_OUT_RGB565,
	DSI_OUT_RGB666,
	DSI_OUT_RGB888,
	DSI_OUT_INVALID
};

enum dsi_input_fmt {
	DSI_IN_FMT_RGB565 = 0,
	DSI_IN_FMT_RGB666,
	DSI_IN_FMT_RGB666LS,
	DSI_IN_FMT_RGB888,
	DSI_IN_FMT_YUV422 = 6,
	DSI_IN_FMT_YUV420 = 9
};

enum dsi_subdev_pads {
	DSI_SUBDEV_SINK = 0,
	DSI_SUBDEV_SOURCE,
	DSI_SUBDEV_PAD_NUM,
};

/* The register definition of MIPI_DSI Rx */
#define DSI_DEV_CTL                             (0x000)
#define DSI_VDI_CFG                             (0x004)
#define DSI_VDI_TX_DELAY                        (0x008)
#define DSI_CDI_CFG                             (0x020)
#define DSI_CDI_CLK_CFG                         (0x024)
#define DSI_CDI_RDY_TO_CNT                      (0x028)
#define DSI_CDI_RESP_TO_CNT                     (0x02C)
#define DSI_CDI_LPTX_DATA                       (0x050)
#define DSI_CDI_LPRX_DATA                       (0x054)
#define DSI_CDI_LP_IRQ_EN                       (0x058)
#define DSI_CDI_LP_IRQ_ST                       (0x05C)
#define DSI_IRQ_ST_MAIN                         (0x080)
#define DSI_FIFO_ST                             (0x084)
#define DSI_PHY_CLK_ST                          (0x120)
#define DSI_PHY_DATA_ST                         (0x124)
#define DSI_IRQ_ST_PHY_FATAL                    (0x200)
#define DSI_IRQ_EN_PHY_FATAL                    (0x204)
#define DSI_IRQ_FORCE_PHY_FATAL                 (0x208)
#define DSI_IRQ_ST_PHY                          (0x210)
#define DSI_IRQ_EN_PHY                          (0x214)
#define DSI_IRQ_FORCE_PHY                       (0x218)
#define DSI_IRQ_ST_DSI_DEV_FATAL                (0x220)
#define DSI_IRQ_EN_DSI_DEV_FATAL                (0x224)
#define DSI_IRQ_FORCE_DSI_DEV_FATAL             (0x228)
#define DSI_IRQ_ST_DSI_DEV                      (0x230)
#define DSI_IRQ_EN_DSI_DEV                      (0x234)
#define DSI_IRQ_FORCE_DSI_DEV                   (0x238)
#define DSI_IRQ_ST_CDI_FATAL                    (0x240)
#define DSI_IRQ_EN_CDI_FATAL                    (0x244)
#define DSI_IRQ_FORCE_CDI_FATAL                 (0x248)
#define DSI_IRQ_ST_CDI                          (0x250)
#define DSI_IRQ_EN_CDI                          (0x254)
#define DSI_IRQ_FORCE_CDI                       (0x258)
#define DSI_IRQ_ST_VDI_FATAL                    (0x260)
#define DSI_IRQ_EN_VDI_FATAL                    (0x264)
#define DSI_IRQ_FORCE_VDI_FATAL                 (0x268)
#define DSI_IRQ_ST_VDI                          (0x270)
#define DSI_IRQ_EN_VDI                          (0x274)
#define DSI_IRQ_FORCE_VDI                       (0x278)
#define DSI_IRQ_ST_FIFO_FATAL                   (0x280)
#define DSI_IRQ_EN_FIFO_FATAL                   (0x284)
#define DSI_IRQ_FORCE_FIFO_FATAL                (0x288)
#define DSI_IRQ_ST_ERR_RPT                      (0x2B0)
#define DSI_IRQ_EN_ERR_RPT                      (0x2B4)
#define DSI_IRQ_FORCE_ERR_RPT                   (0x2B8)
#define DSI_IRQ_ST_RX_TRIGGERS                  (0x2D0)
#define DSI_IRQ_EN_RX_TRIGGERS                  (0x2D4)
#define DSI_IRQ_FORCE_RX_TRIGGERS               (0x2D8)
#define DSI_WB_CTL                              (0x500)
#define DSI_WB_IRQ_SOURCE                       (0x504)
#define DSI_WB_IRQ_EN                           (0x508)
#define DSI_WB_IRQ_ST                           (0x50C)
#define DSI_WB_UPDATE                           (0x510)
#define DSI_WB_IMG_HSIZE                        (0x520)
#define DSI_WB_IMG_VSIZE                        (0x524)
#define DSI_WB_LINE_NUM                         (0x528)
#define DSI_WB_CAP_CTL                          (0x530)
#define DSI_WB_FRA_NUM                          (0x534)
#define DSI_WB_CURRENT_FRAME                    (0x538)
#define DSI_WB_HOR_SIZE                         (0x540)
#define DSI_WB_VER_SIZE                         (0x544)
#define DSI_WB_BASE_Y_L                         (0x550)
#define DSI_WB_BASE_C_L                         (0x554)
#define DSI_WB_BASE_YC_H                        (0x558)
#define DSI_WB_STRIDE_Y                         (0x560)
#define DSI_WB_STRIDE_C                         (0x564)
#define DSI_WB_TIMEOUT                          (0x568)
#define DSI_WB_AXI_QOS_CFG                      (0xF00)

#define DSI_DEV_VERSION                         (0xFFC)

#define DSI_FORCE_REG_OFFSET                    (8)

/* The field definition of DSI_DEV_CTL */
#define DSI_DEV_CTL_HSRX_EOTP_EN                BIT(26)
#define DSI_DEV_CTL_LPTX_EOTP_EN                BIT(25)
#define DSI_DEV_CTL_LPRX_EOTP_EN                BIT(24)
#define DSI_DEV_CTL_LANES_NUM_MASK              GENMASK(17, 16)
#define DSI_DEV_CTL_LANES_NUM_SHIFT             (16)
#define DSI_DEV_CTL_PHY_RST                     BIT(5)
#define DSI_DEV_CTL_PHY_POWERON                 BIT(4)
#define DSI_DEV_CTL_SOFT_RST                    BIT(0)

/* The field definition of DSI_VDI_CFG */
#define DSI_VDI_CFG_VALID_VC_MASK               GENMASK(5, 4)
#define DSI_VDI_CFG_VALID_VC_SHIFT              (4)
#define DSI_VDI_CFG_EVENT_MODE                  BIT(0)

/* The field definition of DSI_VDI_TX_DELAY */
#define DSI_VDI_TX_DELAY_FIFO_HS_BYPASS         BIT(24)
#define DSI_VDI_TX_DELAY_TIME_MASK              GENMASK(15, 0)
#define DSI_VDI_TX_DELAY_TIME_SHIFT             (0)

/* The field definition of DSI_CDI_CFG */
#define DSI_CDI_CFG_DCS_DATA_TYPE_MASK          GENMASK(19, 16)
#define DSI_CDI_CFG_DCS_DATA_TYPE_SHIFT         (16)
#define DSI_CDI_CFG_VALID_VC3                   BIT(3)
#define DSI_CDI_CFG_VALID_VC2                   BIT(2)
#define DSI_CDI_CFG_VALID_VC1                   BIT(1)
#define DSI_CDI_CFG_VALID_VC0                   BIT(0)

/* The field definition of DSI_CDI_CLK_CFG */
#define DSI_CDI_CLK_CFG_TX_ESC_CLK_DIV_MASK     GENMASK(7, 0)
#define DSI_CDI_CLK_CFG_TX_ESC_CLK_DIV_SHIFT    (0)

/* The field definition of DSI_CDI_RDY_TO_CNT */
#define DSI_CDI_RDY_TO_CNT_MASK                 GENMASK(15, 0)
#define DSI_CDI_RDY_TO_CNT_SHIFT                (0)

/* The field definition of DSI_CDI_LPTX_DATA */
#define DSI_CDI_LPTX_DATA_BYTE3_MASK            GENMASK(31, 24)
#define DSI_CDI_LPTX_DATA_BYTE3_SHIFT           (24)
#define DSI_CDI_LPTX_DATA_WORD_CNT_MASK         GENMASK(23, 8)
#define DSI_CDI_LPTX_DATA_WORD_CNT_SHIFT        (8)
#define DSI_CDI_LPTX_DATA_VC_MASK               GENMASK(7, 6)
#define DSI_CDI_LPTX_DATA_VC_SHIFT              (6)
#define DSI_CDI_LPTX_DATA_TYPE_MASK             GENMASK(5, 0)
#define DSI_CDI_LPTX_DATA_TYPE_SHIFT            (0)

/* The field definition of DSI_CDI_LP_IRQ_EN & _ST */
#define DSI_CDI_LP_IRQ_LPRX_PACKET_VALID        BIT(5)
#define DSI_CDI_LP_IRQ_LPTX_PACKET_RDY          BIT(4)
#define DSI_CDI_LP_IRQ_LPRX_FIFO_FULL           BIT(3)
#define DSI_CDI_LP_IRQ_LPRX_FIFO_NOT_EMPTY      BIT(2)
#define DSI_CDI_LP_IRQ_LPTX_FIFO_FULL           BIT(1)
#define DSI_CDI_LP_IRQ_LPTX_FIFO_EMPTY          BIT(0)
#define DSI_CDI_LP_IRQ_CARED \
		(DSI_CDI_LP_IRQ_LPRX_PACKET_VALID | \
		DSI_CDI_LP_IRQ_LPTX_PACKET_RDY | \
		DSI_CDI_LP_IRQ_LPRX_FIFO_FULL | \
		DSI_CDI_LP_IRQ_LPTX_FIFO_FULL)

/* The field definition of DSI_IRQ_ST_MAIN */
#define DSI_IRQ_ST_MAIN_RX_TRIGGERS             BIT(22)
#define DSI_IRQ_ST_MAIN_ERR_RPT                 BIT(21)
#define DSI_IRQ_ST_MAIN_VDI                     BIT(19)
#define DSI_IRQ_ST_MAIN_CDI                     BIT(18)
#define DSI_IRQ_ST_MAIN_DSI_DEV                 BIT(17)
#define DSI_IRQ_ST_MAIN_PHY                     BIT(16)
#define DSI_IRQ_ST_MAIN_FIFO_FATAL              BIT(4)
#define DSI_IRQ_ST_MAIN_VDI_FATAL               BIT(3)
#define DSI_IRQ_ST_MAIN_CDI_FATAL               BIT(2)
#define DSI_IRQ_ST_MAIN_DSI_DEV_FATAL           BIT(1)
#define DSI_IRQ_ST_MAIN_PHY_FATAL               BIT(0)

/* The field definition of DSI_FIFO_ST */
#define DSI_FIFO_ST_CDI_PIX_FIFO_EMPTY          BIT(11)
#define DSI_FIFO_ST_CDI_PIX_FIFO_FULLVDI        BIT(10)
#define DSI_FIFO_ST_VDI_CTRL_FIFO_EMPTY         BIT(9)
#define DSI_FIFO_ST_VDI_CTRL_FIFO_FULL          BIT(8)
#define DSI_FIFO_ST_CDI_PLD_FIFO_EMPTY          BIT(5)
#define DSI_FIFO_ST_CDI_PLD_FIFO_FULL           BIT(4)
#define DSI_FIFO_ST_CDI_HDR_FIFO_EMPTY          BIT(3)
#define DSI_FIFO_ST_CDI_HDR_FIFO_FULL           BIT(2)
#define DSI_FIFO_ST_LPDT_FIFO_EMPTY             BIT(1)
#define DSI_FIFO_ST_LPDT_FIFO_FULL              BIT(0)

/* The field definition of DSI_PHY_CLK_ST */
#define DSI_PHY_CLK_ST_RX_CLK_ACTIVE_HS         BIT(2)
#define DSI_PHY_CLK_ST_RX_ULP_CLK_NOTCLK        BIT(1)
#define DSI_PHY_CLK_ST_STOP_STATE_CLKCLK        BIT(0)

/* The field definition of DSI_PHY_DATA_ST */
#define DSI_PHY_DATA_ST_DIRECTION               BIT(16)
#define DSI_PHY_DATA_ST_RX_ULPS_ESC3DATA        BIT(11)
#define DSI_PHY_DATA_ST_RX_ULPS_ESC2DATA        BIT(10)
#define DSI_PHY_DATA_ST_RX_ULPS_ESC1DATA        BIT(9)
#define DSI_PHY_DATA_ST_RX_ULPS_ESC0DATA        BIT(8)
#define DSI_PHY_DATA_ST_STOP_STATE_DATA3DATA    BIT(3)
#define DSI_PHY_DATA_ST_STOP_STATE_DATA2DATA    BIT(2)
#define DSI_PHY_DATA_ST_STOP_STATE_DATA1DATA    BIT(1)
#define DSI_PHY_DATA_ST_STOP_STATE_DATA0DATA    BIT(0)

/* The field definition of DSI_IRQ_EN & ST & FORCE_PHY_FATAL */
#define DSI_IRQ_PHY_FATAL_L3_ERR_CONTROL        BIT(26)
#define DSI_IRQ_PHY_FATAL_L3_ERR_ESC            BIT(25)
#define DSI_IRQ_PHY_FATAL_L3_ERR_SOT_SYNC_HS    BIT(24)
#define DSI_IRQ_PHY_FATAL_L2_ERR_CONTROL        BIT(18)
#define DSI_IRQ_PHY_FATAL_L2_ERR_ESC            BIT(17)
#define DSI_IRQ_PHY_FATAL_L2_ERR_SOT_SYNC_HS    BIT(16)
#define DSI_IRQ_PHY_FATAL_SKEW                  BIT(11)
#define DSI_IRQ_PHY_FATAL_L1_ERR_CONTROL        BIT(10)
#define DSI_IRQ_PHY_FATAL_L1_ERR_ESC            BIT(9)
#define DSI_IRQ_PHY_FATAL_L1_ERR_SOT_SYNC_HS    BIT(8)
#define DSI_IRQ_PHY_FATAL_LPTX_TO               BIT(7)
#define DSI_IRQ_PHY_FATAL_L0_ERR_CD_LP1         BIT(5)
#define DSI_IRQ_PHY_FATAL_L0_ERR_CD_LP0         BIT(4)
#define DSI_IRQ_PHY_FATAL_L0_ERR_SYNC_ESC       BIT(3)
#define DSI_IRQ_PHY_FATAL_L0_ERR_CONTROL        BIT(2)
#define DSI_IRQ_PHY_FATAL_L0_ERR_ESC            BIT(1)
#define DSI_IRQ_PHY_FATAL_L0_ERR_SOT_SYNC_HS    BIT(0)

/* The field definition of DSI_IRQ_EN & ST & FORCE_PHY */
#define DSI_IRQ_PHY_HSRX_TO                     BIT(17)
#define DSI_IRQ_PHY_LPTX_RDY_TO                 BIT(16)
#define DSI_IRQ_PHY_L3_ERR_SOT_HS               BIT(3)
#define DSI_IRQ_PHY_L2_ERR_SOT_HS               BIT(2)
#define DSI_IRQ_PHY_L1_ERR_SOT_HS               BIT(1)
#define DSI_IRQ_PHY_L0_ERR_SOT_HS               BIT(0)

/* The field definition of DSI_IRQ_EN & ST & FORCE_DSI_DEV_FATAL */
#define DSI_IRQ_DSI_DEV_FATAL_INVALID_DT        BIT(18)
#define DSI_IRQ_DSI_DEV_FATAL_CMD_SEQ_ERR       BIT(17)
#define DSI_IRQ_DSI_DEV_FATAL_HDR_ERR           BIT(16)
#define DSI_IRQ_DSI_DEV_FATAL_VC3_PLD_MISM_ERR  BIT(7)
#define DSI_IRQ_DSI_DEV_FATAL_VC2_PLD_MISM_ERR  BIT(6)
#define DSI_IRQ_DSI_DEV_FATAL_VC1_PLD_MISM_ERR  BIT(5)
#define DSI_IRQ_DSI_DEV_FATAL_VC0_PLD_MISM_ERR  BIT(4)
#define DSI_IRQ_DSI_DEV_FATAL_VC3_PLD_ERR       BIT(3)
#define DSI_IRQ_DSI_DEV_FATAL_VC2_PLD_ERR       BIT(2)
#define DSI_IRQ_DSI_DEV_FATAL_VC1_PLD_ERR       BIT(1)
#define DSI_IRQ_DSI_DEV_FATAL_VC0_PLD_ERR       BIT(0)

/* The field definition of DSI_IRQ_EN & ST & FORCE_DSI_DEV */
#define DSI_IRQ_DSI_DEV_EOTP_ERR                BIT(4)
#define DSI_IRQ_DSI_DEV_VC3_HDR_ERR             BIT(3)
#define DSI_IRQ_DSI_DEV_VC2_HDR_ERR             BIT(2)
#define DSI_IRQ_DSI_DEV_VC1_HDR_ERR             BIT(1)
#define DSI_IRQ_DSI_DEV_VC0_HDR_ERR             BIT(0)

/* The field definition of DSI_IRQ_EN & ST & FORCE_CDI_FATAL */
#define DSI_IRQ_CDI_FATAL_RESP_INVALID_DT       BIT(1)
#define DSI_IRQ_CDI_FATAL_RESP_TO               BIT(0)

/* The field definition of DSI_IRQ_EN & ST & FORCE_CDI */
#define DSI_IRQ_CDI_RESP_DELAY                  BIT(6)
#define DSI_IRQ_CDI_RESP_INVALID_VC             BIT(5)
#define DSI_IRQ_CDI_RESP_MISMATCH               BIT(4)
#define DSI_IRQ_CDI_INVALID_VC                  BIT(1)
#define DSI_IRQ_CDI_RDY_TO                      BIT(0)

/* The field definition of DSI_IRQ_EN & ST & FORCE_VDI_FATAL */
#define DSI_IRQ_VDI_FATAL_PIXEL_MISMATCH        BIT(1)
#define DSI_IRQ_VDI_FATAL_TIMING_ERR            BIT(0)

/* The field definition of DSI_IRQ_EN & ST & FORCE_VDI */
#define DSI_IRQ_VDI_HLINE_ERR                   BIT(1)
#define DSI_IRQ_VDI_INVALID_VC                  BIT(0)

/* The field definition of DSI_IRQ_EN & ST & FORCE_FIFO_FATAL */
#define DSI_IRQ_FIFO_FATAL_VDI_PIX_UF            BIT(18)
#define DSI_IRQ_FIFO_FATAL_VDI_PIX_OF            BIT(17)
#define DSI_IRQ_FIFO_FATAL_VDI_CTRL_OF           BIT(16)
#define DSI_IRQ_FIFO_FATAL_CDI_PLD_OF            BIT(9)
#define DSI_IRQ_FIFO_FATAL_CDI_HDR_OF            BIT(8)
#define DSI_IRQ_FIFO_FATAL_LPTX_OF               BIT(1)
#define DSI_IRQ_FIFO_FATAL_LPRX_OF               BIT(0)

/* The field definition of DSI_IRQ_EN & ST & FORCE_ERR_RPT */
#define DSI_IRQ_ERR_RPT_RX_INVALID_CODE_HS      BIT(16)
#define DSI_IRQ_ERR_RPT_PROTOCOL                BIT(15)
#define DSI_IRQ_ERR_RPT_WC_MISMATCH             BIT(13)
#define DSI_IRQ_ERR_RPT_INVALID_VC              BIT(12)
#define DSI_IRQ_ERR_RPT_INVALID_DT              BIT(11)
#define DSI_IRQ_ERR_RPT_CRC                     BIT(10)
#define DSI_IRQ_ERR_RPT_ECC_MULTI_BIT           BIT(9)
#define DSI_IRQ_ERR_RPT_ECC_1BIT                BIT(8)
#define DSI_IRQ_ERR_RPT_CONTENTION              BIT(7)
#define DSI_IRQ_ERR_RPT_CTRL                    BIT(6)
#define DSI_IRQ_ERR_RPT_PERIPHERAL_TO           BIT(5)
#define DSI_IRQ_ERR_RPT_SYNC_ESC                BIT(4)
#define DSI_IRQ_ERR_RPT_ESC                     BIT(3)
#define DSI_IRQ_ERR_RPT_EOT                     BIT(2)
#define DSI_IRQ_ERR_RPT_SOT_SYNC                BIT(1)
#define DSI_IRQ_ERR_RPT_SOT                     BIT(0)

/* The field definition of DSI_IRQ_EN & ST & FORCE_RX_TRIGGERS */
#define DSI_IRQ_RX_TRIGGERS_ALL_MASK            GENMASK(3, 0)
#define DSI_IRQ_RX_TRIGGERS(n)                  (BIT(0) << (n))

/* The field definition of DSI_WB_CTL */
#define DSI_WB_CTL_AXI_RESP_EN                  BIT(16)
#define DSI_WB_CTL_VU_MODE                      BIT(4)
#define DSI_WB_CTL_DROP_FRAME_EN                BIT(2)
#define DSI_WB_CTL_CLR                          BIT(1)
#define DSI_WB_CTL_EN                           BIT(0)

/* The field definition of DSI_WB_IRQ_EN & ST */
#define DSI_WB_IRQ_CLOSE_DONE                   BIT(17)
#define DSI_WB_IRQ_UPDATE_DONE                  BIT(16)
#define DSI_WB_IRQ_CAPTURE_DONE                 BIT(3)
#define DSI_WB_IRQ_LINEMEET                     BIT(2)
#define DSI_WB_IRQ_TIMEOUT                      BIT(1)
#define DSI_WB_IRQ_FINISH_DONE                  BIT(0)
#define DSI_WB_IRQ_CARED \
		(DSI_WB_IRQ_CLOSE_DONE | DSI_WB_IRQ_LINEMEET | \
		DSI_WB_IRQ_TIMEOUT | DSI_WB_IRQ_FINISH_DONE)

/* The field definition of DSI_WB_IMG_HSIZE & VSIZE */
#define DSI_WB_IMG_SIZE_MASK                    GENMASK(15, 0)
#define DSI_WB_IMG_SIZE_SHIFT                   (0)

/* The field definition of DSI_WB_LINE_NUM */
#define DSI_WB_LINE_NUM_MASK                    GENMASK(15, 0)
#define DSI_WB_LINE_NUM_SHIFT                   (0)

/* The field definition of DSI_WB_CAP_CTL */
#define DSI_WB_CAP_CTL_CAP_OFF_FORCE            BIT(1)
#define DSI_WB_CAP_CTL_CAP_ON                   BIT(0)

/* The field definition of DSI_WB_FRA_NUM */
#define DSI_WB_FRA_NUM_VIDEO_CTL                BIT(31)
#define DSI_WB_FRA_NUM_MASK                     GENMASK(29, 16)
#define DSI_WB_FRA_NUM_SHIFT                    (16)
#define DSI_WB_FRA_NUM_FRA_BEG_MASK             GENMASK(13, 0)
#define DSI_WB_FRA_NUM_FRA_BEG_SHIFT            (0)

/* The field definition of DSI_WB_CURRENT_FRAME */
#define DSI_WB_CURRENT_FRAME_MASK               GENMASK(14, 0)
#define DSI_WB_CURRENT_FRAME_SHIFT              (0)

/* The field definition of DSI_WB_HOR & VER_SIZE */
#define DSI_WB_HV_SIZE_MASK                     GENMASK(29, 16)
#define DSI_WB_HV_SIZE_SHIFT                    (16)
#define DSI_WB_HV_SIZE_BEG_MASK                 GENMASK(13, 0)
#define DSI_WB_HV_SIZE_BEG_SHIFT                (0)
#define DSI_WB_HV_SIZE(size, offset) ((size) << DSI_WB_HV_SIZE_SHIFT | (offset))

/* The field definition of DSI_WB_BASE_YC_H */
#define DSI_WB_BASE_YC_H_C_MASK                 GENMASK(15, 8)
#define DSI_WB_BASE_YC_H_C_SHIFT                (8)
#define DSI_WB_BASE_YC_H_Y_MASK                 GENMASK(7, 0)
#define DSI_WB_BASE_YC_H_Y_SHIFT                (0)

/* The field definition of DSI_WB_STRIDE_Y & C */
#define DSI_WB_STRIDE_MASK                      GENMASK(15, 0)
#define DSI_WB_STRIDE_SHIFT                     (0)

/* The field definition of DSI_WB_AXI_QOS_CFG */
#define DSI_WB_QOS_CTL                          BIT(31)
#define DSI_WB_QOS_LV1_MASK                     GENMASK(27, 20)
#define DSI_WB_QOS_LV1_SHIFT                    (20)
#define DSI_WB_QOS_LV0_MASK                     GENMASK(19, 12)
#define DSI_WB_QOS_LV0_SHIFT                    (12)
#define DSI_WB_QOS_CFG_H_MASK                   GENMASK(11, 8)
#define DSI_WB_QOS_CFG_H_SHIFT                  (8)
#define DSI_WB_QOS_CFG_M_MASK                   GENMASK(7, 4)
#define DSI_WB_QOS_CFG_M_SHIFT                  (4)
#define DSI_WB_QOS_CFG_L_MASK                   GENMASK(3, 0)
#define DSI_WB_QOS_CFG_L_SHIFT                  (0)

// #define DSI_USE_ERR_RPT_IRQ
// #define DSI_USE_DSI_DEV_IRQ
// #define DSI_USE_DSI_DEV_FATAL_IRQ
// #define DSI_USE_CDI

#ifndef MHZ
#define MHZ	(1000 * 1000)
#endif

extern const struct v4l2_subdev_ops aic_dsi_subdev_ops;

/*
 * Header word of a packet popped from DSI_CDI_LPRX_DATA (see the d33x
 * DSI-RX register spec, CDI_LPRX_DATA). Declared LSB-first so the bitfield
 * order matches the register layout on this little-endian target:
 *   cnt        [15:0]  short packet: DATA0 (low byte) / DATA1 (high byte);
 *                      long packet: payload length in bytes
 *   data_type  [21:16] MIPI DSI packet Data Type (see <video/mipi_display.h>)
 *   vc         [23:22] virtual channel number, 0-3
 *   padding    [31:24] reserved
 * The 2nd and following words read from the same register are the payload
 * bytes, in LSB order.
 */
struct aic_dsi_cdi_rx_head {
	unsigned int cnt:16;
	unsigned int data_type:6;
	unsigned int vc:2;
	unsigned int padding:8;
};

/*
 * Header word for a packet pushed to DSI_CDI_LPTX_DATA (see the d33x
 * DSI-RX register spec, CDI_LPTX_DATA). Declared LSB-first so the bitfield
 * order matches the register layout on this little-endian target:
 *   data_type  [5:0]   MIPI DSI packet Data Type (see <video/mipi_display.h>)
 *   vc         [7:6]   virtual channel number, 0-3
 *   cnt        [23:8]  short packet: DATA0 (low byte) / DATA1 (high byte);
 *                      long packet: payload length in bytes (word count)
 *   data_byte3 [31:24] long packet 4-byte header: the 4th data byte
 */
struct aic_dsi_cdi_tx_head {
	unsigned int data_type:6;
	unsigned int vc:2;
	unsigned int cnt:16;
	unsigned int data_byte3:8;
};

struct aic_dsi_irq_bit {
	u32 mask;
	char *desc;
};

struct aic_dsi_config {
	/* Input format */
	enum dsi_input_fmt	input_fmt;
	enum v4l2_field		field;
	u32			data_lanes;
	u32			hmargin;
	u32			vmargin;

	/*
	 * Input timing/format taken from DT. The DSI input comes from an
	 * external source, so there is no in-SoC source subdev to query
	 * (same situation as LVDS Rx): pixel rate, lane count and format
	 * are described by the controller's own DT node.
	 */
	u32			pixclk;
	u32			def_width;
	u32			def_height;
	u32			def_mbus_code;

	/*
	 * HS-RX EoTP handling (DSI_DEV_CTL.HSRX_EOTP_EN), from the DT property
	 * "aic,hs-eotp" (bool: present = on, absent = off). Set it for a source
	 * that appends an EoTP after every HS packet; otherwise the RX folds the
	 * trailing EoTP into the payload and reports a CRC/EoTP error on every
	 * packet.
	 */
	bool			hs_eotp;

	/*
	 * VDI packet mode and the VC carrying the video stream. Defaults
	 * match the common case (event_mode = true i.e. event/burst, video_vc
	 * = 0); a pulse-mode source opts in via "aic,pulse-mode", a non-zero
	 * VC via "aic,video-vc". Programmed into DSI_VDI_CFG before streaming.
	 */
	bool			event_mode;
	u32			video_vc;

	/*
	 * CDI (Command Data Interface) LP command channel enable, from the DT
	 * property "aic,cdi-enable" (bool: present = on, absent = off). When
	 * enabled, CDI_CFG is programmed with the storage format from
	 * input_fmt for DCS-WMS/WMC payload interpretation.
	 */
	bool			cdi_enable;

	/* Output format */
	enum dsi_output_fmt	output_fmt;
	u32			width;
	u32			height;
	u32			stride[DSI_MAX_PLANE];
	u32			sizeimage[DSI_MAX_PLANE];
};

struct aic_dsi_stat {
	unsigned long	timestamp; // tick of previous show
	u32		sequence;
	u32		done;
	u32		update;
	u32		drop;
	u32		no_buf;
	u32		rx_trigger;
	u32		err_report;
	u32		fifo_fatal;
	u32		vdi;
	u32		vdi_fatal;
	u32		cdi;
	u32		cdi_fatal;
	u32		cdi_fifo;
	u32		dsi_dev;
	u32		dsi_dev_fatal;
	u32		phy;
	u32		phy_fatal;
	u32		wb_timeout;
	u32		irq_total;
	/* [0]=RX_TRI [1]=ERR_RPT [2]=DSI_DEV [3]=PHY [4]=FATAL [5]=VDI/CDI */
	u32		irq_main[6];
};

struct aic_dsi_vdev {
	struct video_device	vdev;
	struct media_pad	vdev_pad;
	struct aic_dsi		*dsi;
	u32			ch;

	struct vb2_v4l2_buffer	*vbuf[DSI_MAX_BUF];

	/* Videobuf2 */
	struct vb2_queue	queue;
	struct list_head	buf_list;
	spinlock_t		qlock;

	struct mutex		lock;
	struct aic_dsi_stat	stat;
	bool			streaming;
	bool			cdi_tx_ready;
	struct completion	finished;
};

struct aic_dsi {
	/* Device resources */
	struct device			*dev;
	void __iomem			*regs;
	struct clk			*clk;
	struct reset_control		*rst;
	struct regmap			*syscfg; /* SYSCFG regmap, optional */
	s32				irq;
	u32				ch_num;

	struct aic_dsi_config		cfg; /* The configuration of DSI HW */
	struct v4l2_pix_format_mplane	fmt; /* The format of output data */

	struct phy			*dphy;
	union phy_configure_opts	dphy_opts;

	/* Main Device */
	struct v4l2_device		v4l2;
	struct media_device		mdev;

	struct aic_dsi_vdev		*dsi_vdev;

	/* Local subdev */
	struct v4l2_subdev		subdev;
	struct media_pad		subdev_pads[DSI_SUBDEV_PAD_NUM];
	struct v4l2_mbus_framefmt	subdev_fmt;

	u32				ref_cnt;
};

struct aic_dsi_buf {
	struct vb2_v4l2_buffer	vb;
	struct list_head	list;
	dma_addr_t		paddr[DSI_MAX_PLANE];
	bool			hw_using;
};

/* Defined in aic_dsi_buf.c */

irqreturn_t aic_dsi_isr(int irq, void *data);
int aic_dsi_buf_register(struct aic_dsi *dsi);
void aic_dsi_buf_unregister(struct aic_dsi *dsi);
int aic_dsi_video_register(struct aic_dsi *dsi);
void aic_dsi_wait_streaming(struct aic_dsi_vdev *dsi_cdev);

/* Defined in aic_dsi_video.c */

int aic_dsi_fmt_to_bpp(enum dsi_input_fmt fmt);

/* Some API of register, Defined in aic_dsi_hw.c */

extern struct aic_dsi_irq_bit g_dsi_rx_triggers_irq_bits[];
extern struct aic_dsi_irq_bit g_dsi_err_rpt_irq_bits[];
extern struct aic_dsi_irq_bit g_dsi_vdi_irq_bits[];
extern struct aic_dsi_irq_bit g_dsi_cdi_irq_bits[];
extern struct aic_dsi_irq_bit g_dsi_dev_irq_bits[];
extern struct aic_dsi_irq_bit g_dsi_phy_irq_bits[];
extern struct aic_dsi_irq_bit g_dsi_fifo_fatal_irq_bits[];
extern struct aic_dsi_irq_bit g_dsi_vdi_fatal_irq_bits[];
extern struct aic_dsi_irq_bit g_dsi_cdi_fatal_irq_bits[];
extern struct aic_dsi_irq_bit g_dsi_dev_fatal_irq_bits[];
extern struct aic_dsi_irq_bit g_dsi_phy_fatal_irq_bits[];

void aic_dsi_dphy_reset(struct aic_dsi *dsi);
void aic_dsi_dphy_poweron(struct aic_dsi *dsi);

void aic_dsi_reset(struct aic_dsi *dsi);
void aic_dsi_enable(struct aic_dsi *dsi, bool enable);

void aic_dsi_cdi_reset(struct aic_dsi *dsi);
void aic_dsi_cdi_enable(struct aic_dsi *dsi, bool enable);
int aic_dsi_cdi_rx_data(struct aic_dsi *dsi);
void aic_dsi_cdi_tx_data(struct aic_dsi *dsi, int val);
int aic_dsi_handle_cdi(struct aic_dsi *dsi);

void aic_dsi_wb_enable(struct aic_dsi *dsi, bool enable);
bool aic_dsi_wb_has_irq(struct aic_dsi *dsi);
void aic_dsi_wb_qos_set(struct aic_dsi *dsi);

void aic_dsi_capture_start(struct aic_dsi *dsi);
void aic_dsi_capture_stop(struct aic_dsi *dsi);
void aic_dsi_clr_fifo(struct aic_dsi *dsi);

int aic_dsi_clr_irq_main(struct aic_dsi *dsi);
int aic_dsi_clr_irq_pkt_fatal(struct aic_dsi *dsi);
int aic_dsi_clr_irq_pkt(struct aic_dsi *dsi);
int aic_dsi_clr_irq_frame_fatal(struct aic_dsi *dsi);
int aic_dsi_clr_irq_ipi(struct aic_dsi *dsi);
int aic_dsi_clr_irq_wb(struct aic_dsi *dsi);
int aic_dsi_clr_irq_cdi(struct aic_dsi *dsi);

void aic_dsi_enable_irq_dphy(struct aic_dsi *dsi, bool enable);
void aic_dsi_enable_irq(struct aic_dsi *dsi, bool enable);

void aic_dsi_set_pol(struct aic_dsi *dsi);
void aic_dsi_set_cfg(struct aic_dsi *dsi);
void aic_dsi_update_buf_addr(struct aic_dsi *dsi, struct aic_dsi_buf *buf);
void aic_dsi_update_ctl(struct aic_dsi *dsi);

#endif /* _ARTINCHIP_DSI_RX_H_ */
