// SPDX-License-Identifier: GPL-2.0-only
/*
 * The driver of ArtInChip DIT controller.
 *
 * Copyright (C) 2025 ArtInChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#ifndef _ARTINCHIP_DIT_H_
#define _ARTINCHIP_DIT_H_

#include <media/v4l2-device.h>
#include <media/v4l2-mem2mem.h>
#include <media/videobuf2-v4l2.h>
#include <media/videobuf2-dma-contig.h>
#include <media/v4l2-image-sizes.h>

#include <linux/platform_device.h>

#define DEV_NAME		"aic-dit"

#define DIT_MIN_WIDTH		32
#define DIT_MIN_HEIGHT		32
#define DIT_MAX_WIDTH		HD_1080_WIDTH
#define DIT_MAX_HEIGHT		HD_1080_HEIGHT
#define DIT_DFT_WIDTH		VGA_WIDTH
#define DIT_DFT_HEIGHT		VGA_HEIGHT

#define DIT_MIN_SRC_BUF_NUM		3
#define DIT_MIN_DST_BUF_NUM		2

/* The register definition of DIT */
#define DIT_CTRL                        (0x000)
#define DIT_INT_EN                      (0x004)
#define DIT_INT_STA                     (0x008)
#define DIT_CYCLE                       (0x00C)
#define DIT_SIZE                        (0x010)
#define DIT_IN_STRIDE                   (0x014)
#define DIT_POINT_CNT                   (0x01C)
#define DIT_IN_LOW_ADDR0                (0x020)
#define DIT_IN_LOW_ADDR1                (0x024)
#define DIT_IN_LOW_ADDR2                (0x028)
#define DIT_IN_HIGH_ADDR                (0x02C)
#define DIT_PRE_LOW_ADDR0               (0x030)
#define DIT_PRE_LOW_ADDR1               (0x034)
#define DIT_PRE_LOW_ADDR2               (0x038)
#define DIT_PRE_HIGH_ADDR               (0x03C)
#define DIT_OUT_LOW_ADDR0               (0x040)
#define DIT_OUT_LOW_ADDR1               (0x044)
#define DIT_OUT_HIGH_ADDR               (0x048)
#define DIT_OUT_STRIDE                  (0x04C)
#define DIT_PRE_FLAG_LOW_ADDR           (0x050)
#define DIT_OUT_FLAG_LOW_ADDR           (0x054)
#define DIT_FLAG_HIGH_ADDR              (0x058)
#define DIT_FLAG_STRIDE                 (0x05C)
#define DIT_MOTION_DETECT               (0x060)
#define DIT_MOTION_LUT0                 (0x064)
#define DIT_MOTION_LUT1                 (0x068)
#define DIT_MOTION_LUT2                 (0x06C)
#define DIT_EDGE_TH                     (0x070)
#define DIT_SHOOT_TH                    (0x074)
#define DIT_SUM_DIFF_BASE               (0x078)
#define DIT_VERT                        (0x07C)
#define DIT_RDMA0_CTRL                  (0x080)
#define DIT_RDMA1_CTRL                  (0x084)
#define DIT_WDMA0_CTRL                  (0x08C)
#define DIT_VERSION                     (0x0FC)

/* The field definition of DIT_CTRL */
#define DIT_CTRL_OUTPUT_FORMAT_MASK             GENMASK(18, 16)
#define DIT_CTRL_OUTPUT_FORMAT_SHIFT            (16)
#define DIT_CTRL_INPUT_FORMAT_MASK              GENMASK(14, 12)
#define DIT_CTRL_INPUT_FORMAT_SHIFT             (12)
#define DIT_CTRL_BOT_BASE_EN                    BIT(8)
#define DIT_CTRL_MOTION_DETECT_EN               BIT(4)
#define DIT_CTRL_START                          BIT(1)
#define DIT_CTRL_EN                             BIT(0)

/* The field definition of DIT_INT_EN/DIT_INT_STA */
#define DIT_INT_CLOSE_IRQ                       BIT(8)
#define DIT_INT_ERROR_FRAME                     BIT(6)
#define DIT_INT_CORE_ERR                        BIT(4)
#define DIT_INT_FRAME_FINISH                    BIT(0)
#define DIT_INT_ERR (DIT_INT_CLOSE_IRQ | DIT_INT_ERROR_FRAME | \
		     DIT_INT_CORE_ERR)

/* The field definition of DIT_CYCLE */
#define DIT_CYCLE_MASK                          GENMASK(31, 0)
#define DIT_CYCLE_SHIFT                         (0)

/* The field definition of DIT_SIZE */
#define DIT_SIZE_HEIGHT_MASK                    GENMASK(27, 16)
#define DIT_SIZE_HEIGHT_SHIFT                   (16)
#define DIT_SIZE_WIDTH_MASK                     GENMASK(11, 0)
#define DIT_SIZE_WIDTH_SHIFT                    (0)

/* The field definition of DIT_IN_STRIDE/DIT_OUT_STRIDE */
#define DIT_STRIDE1_MASK                        GENMASK(31, 16)
#define DIT_STRIDE1_SHIFT                       (16)
#define DIT_STRIDE0_MASK                        GENMASK(15, 0)
#define DIT_STRIDE0_SHIFT                       (0)

/* The field definition of DIT_IN_HIGH_ADDR */
#define DIT_IN_HIGH_ADDR2_MASK                  GENMASK(23, 16)
#define DIT_IN_HIGH_ADDR2_SHIFT                 (16)
#define DIT_IN_HIGH_ADDR1_MASK                  GENMASK(15, 8)
#define DIT_IN_HIGH_ADDR1_SHIFT                 (8)
#define DIT_IN_HIGH_ADDR0_MASK                  GENMASK(7, 0)
#define DIT_IN_HIGH_ADDR0_SHIFT                 (0)

/* The field definition of DIT_PRE_HIGH_ADDR */
#define DIT_PRE_HIGH_ADDR2_MASK                 GENMASK(23, 16)
#define DIT_PRE_HIGH_ADDR2_SHIFT                (16)
#define DIT_PRE_HIGH_ADDR1_MASK                 GENMASK(15, 8)
#define DIT_PRE_HIGH_ADDR1_SHIFT                (8)
#define DIT_PRE_HIGH_ADDR0_MASK                 GENMASK(7, 0)
#define DIT_PRE_HIGH_ADDR0_SHIFT                (0)

/* The field definition of DIT_OUT_HIGH_ADDR */
#define DIT_OUT_HIGH_ADDR1_MASK                 GENMASK(15, 8)
#define DIT_OUT_HIGH_ADDR1_SHIFT                (8)
#define DIT_OUT_HIGH_ADDR0_MASK                 GENMASK(7, 0)
#define DIT_OUT_HIGH_ADDR0_SHIFT                (0)

/* The field definition of DIT_FLAG_HIGH_ADDR */
#define DIT_OUT_FLAG_HIGH_ADDR_MASK             GENMASK(15, 8)
#define DIT_OUT_FLAG_HIGH_ADDR_SHIFT            (8)
#define DIT_PRE_FLAG_HIGH_ADDR_MASK             GENMASK(7, 0)
#define DIT_PRE_FLAG_HIGH_ADDR_SHIFT            (0)

/* The field definition of DIT_FLAG_STRIDE */
#define DIT_FLAG_STRIDE_MASK                    GENMASK(15, 0)
#define DIT_FLAG_STRIDE_SHIFT                   (0)

/* The field definition of DIT_MOTION_DETECT */
#define DIT_MOTION_DETECT_MOTION_COUNT_TH_MASK          GENMASK(27, 24)
#define DIT_MOTION_DETECT_MOTION_COUNT_TH_SHIFT         (24)
#define DIT_MOTION_DETECT_SAWTOOTH_DIFF_TH_MASK         GENMASK(23, 16)
#define DIT_MOTION_DETECT_SAWTOOTH_DIFF_TH_SHIFT        (16)
#define DIT_MOTION_DETECT_SAWTOOTH_TH_MASK              GENMASK(12, 8)
#define DIT_MOTION_DETECT_SAWTOOTH_TH_SHIFT             (8)
#define DIT_MOTION_DETECT_UV_THR_MASK                   GENMASK(7, 0)
#define DIT_MOTION_DETECT_UV_THR_SHIFT                  (0)

/* The field definition of DIT_MOTION_LUT0 */
#define DIT_MOTION_LUT0_THRESHOLD5_MASK         GENMASK(30, 26)
#define DIT_MOTION_LUT0_THRESHOLD5_SHIFT        (26)
#define DIT_MOTION_LUT0_THRESHOLD4_MASK         GENMASK(25, 21)
#define DIT_MOTION_LUT0_THRESHOLD4_SHIFT        (21)
#define DIT_MOTION_LUT0_THRESHOLD3_MASK         GENMASK(20, 16)
#define DIT_MOTION_LUT0_THRESHOLD3_SHIFT        (16)
#define DIT_MOTION_LUT0_THRESHOLD2_MASK         GENMASK(14, 10)
#define DIT_MOTION_LUT0_THRESHOLD2_SHIFT        (10)
#define DIT_MOTION_LUT0_THRESHOLD1_MASK         GENMASK(9, 5)
#define DIT_MOTION_LUT0_THRESHOLD1_SHIFT        (5)
#define DIT_MOTION_LUT0_THRESHOLD0_MASK         GENMASK(4, 0)
#define DIT_MOTION_LUT0_THRESHOLD0_SHIFT        (0)

/* The field definition of DIT_MOTION_LUT1 */
#define DIT_MOTION_LUT1_THRESHOLD11_MASK        GENMASK(30, 26)
#define DIT_MOTION_LUT1_THRESHOLD11_SHIFT       (26)
#define DIT_MOTION_LUT1_THRESHOLD10_MASK        GENMASK(25, 21)
#define DIT_MOTION_LUT1_THRESHOLD10_SHIFT       (21)
#define DIT_MOTION_LUT1_THRESHOLD9_MASK         GENMASK(20, 16)
#define DIT_MOTION_LUT1_THRESHOLD9_SHIFT        (16)
#define DIT_MOTION_LUT1_THRESHOLD8_MASK         GENMASK(14, 10)
#define DIT_MOTION_LUT1_THRESHOLD8_SHIFT        (10)
#define DIT_MOTION_LUT1_THRESHOLD7_MASK         GENMASK(9, 5)
#define DIT_MOTION_LUT1_THRESHOLD7_SHIFT        (5)
#define DIT_MOTION_LUT1_THRESHOLD6_MASK         GENMASK(4, 0)
#define DIT_MOTION_LUT1_THRESHOLD6_SHIFT        (0)

/* The field definition of DIT_MOTION_LUT2 */
#define DIT_MOTION_LUT2_THRESHOLD16_MASK        GENMASK(25, 21)
#define DIT_MOTION_LUT2_THRESHOLD16_SHIFT       (21)
#define DIT_MOTION_LUT2_THRESHOLD15_MASK        GENMASK(20, 16)
#define DIT_MOTION_LUT2_THRESHOLD15_SHIFT       (16)
#define DIT_MOTION_LUT2_THRESHOLD14_MASK        GENMASK(14, 10)
#define DIT_MOTION_LUT2_THRESHOLD14_SHIFT       (10)
#define DIT_MOTION_LUT2_THRESHOLD13_MASK        GENMASK(9, 5)
#define DIT_MOTION_LUT2_THRESHOLD13_SHIFT       (5)
#define DIT_MOTION_LUT2_THRESHOLD12_MASK        GENMASK(4, 0)
#define DIT_MOTION_LUT2_THRESHOLD12_SHIFT       (0)

/* The field definition of DIT_EDGE_TH */
#define DIT_EDGE_TH_LR_DIFF_TH_MASK             GENMASK(29, 20)
#define DIT_EDGE_TH_LR_DIFF_TH_SHIFT            (20)
#define DIT_EDGE_TH_DIFF_CUMMULATE_PARA_MASK    GENMASK(17, 12)
#define DIT_EDGE_TH_DIFF_CUMMULATE_PARA_SHIFT   (12)
#define DIT_EDGE_TH_MASK                        GENMASK(8, 0)
#define DIT_EDGE_TH_SHIFT                       (0)

/* The field definition of DIT_SHOOT_TH */
#define DIT_SHOOT_TH_DIR_DIFF_TH_MASK           GENMASK(23, 16)
#define DIT_SHOOT_TH_DIR_DIFF_TH_SHIFT          (16)
#define DIT_SHOOT_TH_SUM_DIFF_SIDE_BASE_MASK    GENMASK(12, 8)
#define DIT_SHOOT_TH_SUM_DIFF_SIDE_BASE_SHIFT   (8)
#define DIT_SHOOT_TH_MASK                       GENMASK(4, 0)
#define DIT_SHOOT_TH_SHIFT                      (0)

/* The field definition of DIT_SUM_DIFF_BASE */
#define DIT_SUM_DIFF_BASE5_MASK    GENMASK(30, 26)
#define DIT_SUM_DIFF_BASE5_SHIFT   (26)
#define DIT_SUM_DIFF_BASE4_MASK    GENMASK(25, 21)
#define DIT_SUM_DIFF_BASE4_SHIFT   (21)
#define DIT_SUM_DIFF_BASE3_MASK    GENMASK(20, 16)
#define DIT_SUM_DIFF_BASE3_SHIFT   (16)
#define DIT_SUM_DIFF_BASE2_MASK    GENMASK(14, 10)
#define DIT_SUM_DIFF_BASE2_SHIFT   (10)
#define DIT_SUM_DIFF_BASE1_MASK    GENMASK(9, 5)
#define DIT_SUM_DIFF_BASE1_SHIFT   (5)
#define DIT_SUM_DIFF_BASE0_MASK    GENMASK(4, 0)
#define DIT_SUM_DIFF_BASE0_SHIFT   (0)

/* The field definition of DIT_VERT */
#define DIT_VERT_SUM_DIFF_RATIO_MASK            GENMASK(21, 16)
#define DIT_VERT_SUM_DIFF_RATIO_SHIFT           (16)
#define DIT_VERT_SUM_DIFF_MAX_THR_MASK          GENMASK(9, 0)
#define DIT_VERT_SUM_DIFF_MAX_THR_SHIFT         (0)

/* The field definition of DIT_RDMA0/RDMA1/WDMA0_CTRL */
#define DIT_DMA_OUTSTANDING_MASK                GENMASK(31, 28)
#define DIT_DMA_OUTSTANDING_SHIFT               (28)
#define DIT_DMA_QOS2_MASK                       GENMASK(27, 24)
#define DIT_DMA_QOS2_SHIFT                      (24)
#define DIT_DMA_QOS1_MASK                       GENMASK(23, 20)
#define DIT_DMA_QOS1_SHIFT                      (20)
#define DIT_DMA_QOS0_MASK                       GENMASK(19, 16)
#define DIT_DMA_QOS0_SHIFT                      (16)
#define DIT_DMA_LVL1_MASK                       GENMASK(15, 8)
#define DIT_DMA_LVL1_SHIFT                      (8)
#define DIT_DMA_LVL0_MASK                       GENMASK(7, 0)
#define DIT_DMA_LVL0_SHIFT                      (0)

enum dit_io_fmt {
	DIT_FMT_YUV420P = 0,
	DIT_FMT_NV12,
	DIT_FMT_NV21,
	DIT_FMT_YUV422P,
	DIT_FMT_NV16,
	DIT_FMT_NV61
};

struct aic_dit_ctx {
	struct v4l2_fh		fh;
	struct aic_dit_dev	*dit;

	enum dit_io_fmt src_fmt;
	enum dit_io_fmt dst_fmt;
	struct v4l2_pix_format_mplane src_pixfmt;
	struct v4l2_pix_format_mplane dst_pixfmt;

	void			*flag0_buf_vir;
	void			*flag1_buf_vir;
	dma_addr_t		flag0_buf_dma;
	dma_addr_t		flag1_buf_dma;

	struct vb2_v4l2_buffer	*prev;

	u32			sequence;
	bool			aborting;
};

struct aic_dit_dev {
	struct v4l2_device	v4l2_dev;
	struct video_device	vid_dev;
	struct device		*dev;
	struct v4l2_m2m_dev	*m2m_dev;

	struct mutex		mutex;

	void __iomem		*regs;
	struct clk		*clk;
	struct reset_control	*rst;
	u32			clk_rate;

	bool			streaming;
	bool			enable;
};

void dit_enable(struct aic_dit_dev *dit);
void dit_reset(struct aic_dit_dev *dit);
void dit_start(struct aic_dit_dev *dit);
void dit_stop(struct aic_dit_dev *dit);
void dit_bot_base_enable(struct aic_dit_dev *dit, bool enable);
void dit_mot_det_enable(struct aic_dit_dev *dit, bool enable);

int  dit_int_clr(struct aic_dit_dev *dit);
void dit_int_enable(struct aic_dit_dev *dit, bool enable);

void dit_fmt_set(struct aic_dit_dev *dit,
		 enum dit_io_fmt src, enum dit_io_fmt dst);

u32 dit_cycle_get(struct aic_dit_dev *dit);
u32 dit_size_set(struct aic_dit_dev *dit, u16 w, u16 h);

u32 dit_in_buf_set(struct aic_dit_dev *dit, u32 buf0, u32 buf1, u32 buf2);
u32 dit_pre_buf_set(struct aic_dit_dev *dit, u32 buf0, u32 buf1, u32 buf2);
u32 dit_out_buf_set(struct aic_dit_dev *dit, u32 buf0, u32 buf1);
u32 dit_flag_buf_set(struct aic_dit_dev *dit, u32 pre, u32 out);
u32 dit_in_stride_set(struct aic_dit_dev *dit, u16 stride0, u16 stride1);
u32 dit_out_stride_set(struct aic_dit_dev *dit, u16 stride0, u16 stride1);

void dit_lut_set(struct aic_dit_dev *dev);
u32 dit_mot_cnt_get(struct aic_dit_dev *dit);
void dit_qos_set(struct aic_dit_dev *dit);

#endif // end of _ARTINCHIP_DIT_H_
