/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Define the register and struct for ArtInChip DVP controller.
 *
 * Copyright (C) 2020-2026 ArtInChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#ifndef _AIC_DVP_H_
#define _AIC_DVP_H_

#include <media/media-device.h>
#include <media/v4l2-async.h>
#include <media/v4l2-dev.h>
#include <media/v4l2-device.h>
#include <media/v4l2-fwnode.h>
#include <media/videobuf2-core.h>
#include <media/videobuf2-v4l2.h>

#define AIC_DVP_NAME	"aic-dvp"

#define DVP_MAX_CH_NUM		4
#define DVP_MAX_BUF		6
#define DVP_MIN_BUF		3
#define DVP_FRAME_OFFSET	3
#define DVP_MAX_PLANE		2
#define DVP_MAX_HEIGHT		4096U
#define DVP_MAX_WIDTH		4096U

#define DVP_CH_BASE(ch)			(0x100 * ((ch) + 1))
#define DVP_CTL				0x00
#ifdef CONFIG_VIDEO_ARTINCHIP_DVP_V20
#define DVP_CAP_CTL			0x04
#define DVP_DLL_CTL_CFG0		0x10
#define DVP_DLL_PHA_CFG0		0x14
#define DVP_DLL_CTL_CFG1		0x20
#define DVP_DLL_PHA_CFG1		0x24
#define DVP_DLL_CTL_CFG2		0x30
#define DVP_DLL_PHA_CFG2		0x34
#else
#define DVP_IN0_CTL			0x04
#define DVP_IN0_CH_REF_ID		0x08
#define DVP_IN_CTL(ch)			(DVP_IN0_CTL + (ch) * 0x08)
#define DVP_IN_CH_REF_ID(ch)		(DVP_IN0_CH_REF_ID + (ch) * 0x08)
#define DVP_CH_INDEX			0x18
#define DVP_CH_IRQ_ST			0x1C
#endif
#define DVP_IRQ_EN(ch)			(DVP_CH_BASE(ch) + 0x00)
#define DVP_IRQ_STA(ch)			(DVP_CH_BASE(ch) + 0x04)
#define DVP_IRQ_CFG(ch)			(DVP_CH_BASE(ch) + 0x08)
#define DVP_IN_CFG(ch)			(DVP_CH_BASE(ch) + 0x0C)
#define DVP_IN_HOR_SIZE(ch)		(DVP_CH_BASE(ch) + 0x10)
#define DVP_IN_VER_SIZE(ch)		(DVP_CH_BASE(ch) + 0x14)
#define DVP_OUT_HOR_SIZE(ch)		(DVP_CH_BASE(ch) + 0x20)
#define DVP_OUT_FIFO_LEVEL(ch)		(DVP_CH_BASE(ch) + 0x24)
#define DVP_OUT_VER_SIZE(ch)		(DVP_CH_BASE(ch) + 0x28)
#define DVP_OUT_QOS_CFG(ch)		(DVP_CH_BASE(ch) + 0x2C)
#define DVP_OUT_FRA_NUM(ch)		(DVP_CH_BASE(ch) + 0x30)
#define DVP_OUT_CUR_FRA(ch)		(DVP_CH_BASE(ch) + 0x34)
#define DVP_OUT_CTL(ch)			(DVP_CH_BASE(ch) + 0x38)
#define DVP_OUT_UPDATE_CTL(ch)		(DVP_CH_BASE(ch) + 0x3C)
#define DVP_OUT_ADDR_BUF0(ch)		(DVP_CH_BASE(ch) + 0x40)
#define DVP_OUT_ADDR_BUF1(ch)		(DVP_CH_BASE(ch) + 0x44)
#define DVP_OUT_READ_ADDR0(ch)		(DVP_CH_BASE(ch) + 0x48)
#define DVP_OUT_READ_ADDR1(ch)		(DVP_CH_BASE(ch) + 0x4C)
#define DVP_OUT_LINE_STRIDE0(ch)	(DVP_CH_BASE(ch) + 0x50)
#define DVP_OUT_LINE_STRIDE1(ch)	(DVP_CH_BASE(ch) + 0x54)
#define DVP_OUT_ADDR_BUF0_SHA(ch)	(DVP_CH_BASE(ch) + 0x58)
#define DVP_OUT_ADDR_BUF1_SHA(ch)	(DVP_CH_BASE(ch) + 0x5C)
#define DVP_OUT_LINE_STRIDE_SHA(ch)	(DVP_CH_BASE(ch) + 0x60)
#define DVP_SCALER_OUTPUT_SIZE(ch)	(DVP_CH_BASE(ch) + 0xA0)
#define DVP_SCALER_P0_H_INIT_PHASE(ch)	(DVP_CH_BASE(ch) + 0xA4)
#define DVP_SCALER_P0_H_RATIO(ch)	(DVP_CH_BASE(ch) + 0xA8)
#define DVP_SCALER_P1_H_INIT_PHASE(ch)	(DVP_CH_BASE(ch) + 0xAC)
#define DVP_SCALER_P1_H_RATIO(ch)	(DVP_CH_BASE(ch) + 0xB0)
#define DVP_QOS_CFG			0x1B8
#define DVP_VER				0xFFC

/*
 * DVP_CTL (0x00) field definitions
 *
 * DVP v2.0: DVP_CTL holds all format/control fields
 * DVP v2.1: Input-related fields moved to per-channel DVP_INx_CTL;
 *           DVP_CTL retains only global enable/clear/continue/drop
 */
#ifdef CONFIG_VIDEO_ARTINCHIP_DVP_V20
/* --- DVP v2.0 DVP_CTL fields --- */
#define DVP_CTL_DATA_MAPPING_MASK	GENMASK(30, 28)
#define DVP_CTL_DATA_MAPPING_SHIFT	(28)
#define DVP_CTL_AXI_RESP_EN		BIT(24)
#define DVP_CTL_IN_CLK_RISING_ACTIVE	BIT(22)
#define DVP_CTL_CAPTURE_IFULL_EN	BIT(21)
#define DVP_CTL_CLK_GATE_BYPASSCLOCK	BIT(20)
#define DVP_CTL_CH_SEL(v)		((v) << 16)
#define DVP_CTL_CH_SEL_MASK(v)		GENMASK(17, 16)
#define DVP_CTL_OUT_FMT(v)		((v) << 12)
#define DVP_CTL_OUT_FMT_MASK		GENMASK(14, 12)
#define DVP_CTL_DDR_EN			BIT(11)
#define DVP_CTL_RAW_IN_SEQ_SWAP		BIT(10)
#define DVP_CTL_IN_SEQ(v)		((v) << 8)
#define DVP_CTL_IN_SEQ_MASK		GENMASK(9, 8)
#define DVP_CTL_IN_FMT(v)		((v) << 4)
#define DVP_CTL_IN_FMT_MASK		GENMASK(6, 4)
#define DVP_CTL_VEDIO_CONTINUE_EN	BIT(3)
#define DVP_CTL_DROP_FRAME_EN		BIT(2)
#define DVP_CTL_CLR			BIT(1)
#define DVP_CTL_EN			BIT(0)

/* The field definition of DVP_CAP_CTL (DVP v2.0 only) */
#define DVP_CAP_CTL_LVDS_RX_SEL			BIT(20)
#define DVP_CAP_CTL_DELAY_CHAIN_SELINPUT_MASK	GENMASK(16, 12)
#define DVP_CAP_CTL_DELAY_CHAIN_SELINPUT_SHIFT	(12)
#define DVP_CAP_CTL_DELAY_CHAIN_EN		BIT(8)
#define DVP_CAP_CTL_SAMPLE_SEL_MASK		GENMASK(5, 4)
#define DVP_CAP_CTL_SAMPLE_SEL_SHIFT		(4)
#define DVP_CAP_CTL_CAP_PATH_SEL_MASK		GENMASK(1, 0)
#define DVP_CAP_CTL_CAP_PATH_SEL_SHIFT		(0)

/* The field definition of DVP_DLL_CTL_CFGx (DVP v2.0 only) */
#define DVP_DLL_CTL_CFG_FORCE_LOCK		BIT(29)
#define DVP_DLL_CTL_CFG_EN_ATB			BIT(28)
#define DVP_DLL_CTL_CFG_REG_ATBSEL_MASK		GENMASK(26, 24)
#define DVP_DLL_CTL_CFG_REG_ATBSEL_SHIFT	(24)
#define DVP_DLL_CTL_CFG_REG_BYPASS_MASK		GENMASK(21, 20)
#define DVP_DLL_CTL_CFG_REG_BYPASS_SHIFT	(20)
#define DVP_DLL_CTL_CFG_ICP_MASK		GENMASK(17, 16)
#define DVP_DLL_CTL_CFG_ICP_SHIFT		(16)
#define DVP_DLL_CTL_CFG_ICP2_MASK		GENMASK(13, 12)
#define DVP_DLL_CTL_CFG_ICP2_SHIFT		(12)
#define DVP_DLL_CTL_CFG_DQ_DELAY_SEL		BIT(7)
#define DVP_DLL_CTL_CFG_EN_LVS			BIT(5)
#define DVP_DLL_CTL_CFG_EN_LDO			BIT(4)
#define DVP_DLL_CTL_CFG_EN_BYPASS		BIT(3)
#define DVP_DLL_CTL_CFG_EN_CP			BIT(2)
#define DVP_DLL_CTL_CFG_EN_VCDL			BIT(1)
#define DVP_DLL_CTL_CFG_EN			BIT(0)

/* The field definition of DVP_DLL_PHA_CFGx (DVP v2.0 only) */
#define DVP_DLL_PHA_CFG_SEL(v, n)		((v) << ((n) * 4))
#define DVP_DLL_PHA_CFG_MASK(n)			GENMASK((n) * 4 + 3, (n) * 4)

#else /* CONFIG_VIDEO_ARTINCHIP_DVP_V21 */

/* --- DVP v2.1 DVP_CTL fields --- */
#define DVP_CTL_AXI_INTI_THRD(v)	((v) << 8)
#define DVP_CTL_AXI_INTI_THRD_MASK	GENMASK(15, 8)
#define DVP_CTL_CLR_MODE		BIT(7)
#define DVP_CTL_AXI_RESP_EN		BIT(6)
#define DVP_CTL_CAPTURE_IFULL_EN	BIT(5)
#define DVP_CTL_CLK_GATE_BYPASSCLOCK	BIT(4)
#define DVP_CTL_VEDIO_CONTINUE_EN	BIT(3)
#define DVP_CTL_DROP_FRAME_EN		BIT(2)
#define DVP_CTL_CLR			BIT(1)
#define DVP_CTL_EN			BIT(0)

/* --- DVP v2.1 DVP_INx_CTL fields --- */
#define DVP_IN_CTL_DELAY_CHAIN_EN	BIT(30)
#define DVP_IN_CTL_DELAY_CHAIN_SEL(v)	((v) << 24)
#define DVP_IN_CTL_DELAY_CHAIN_SEL_MASK	GENMASK(28, 24)
#define DVP_IN_CTL_DATA_MAPPING(v)	((v) << 20)
#define DVP_IN_CTL_DATA_MAPPING_MASK	GENMASK(22, 20)
#define DVP_IN_CTL_RAW_IN_SEQ_SWAP	BIT(18)
#define DVP_IN_CTL_IN_SEQ(v)		((v) << 16)
#define DVP_IN_CTL_IN_SEQ_MASK		GENMASK(17, 16)
#define DVP_IN_CTL_OUT_FMT(v)		((v) << 12)
#define DVP_IN_CTL_OUT_FMT_MASK		GENMASK(14, 12)
#define DVP_IN_CTL_IN_FMT(v)		((v) << 8)
#define DVP_IN_CTL_IN_FMT_MASK		GENMASK(10, 8)
#define DVP_IN_CTL_CH_SEL(v)		((v) << 4)
#define DVP_IN_CTL_CH_SEL_MASK		GENMASK(5, 4)
#define DVP_IN_CTL_CLK_POL		BIT(2)
#define DVP_IN_CTL_DDR_EN		BIT(1)
#define DVP_IN_CTL_EN			BIT(0)

/* --- DVP v2.1 DVP_CH_REF_ID fields --- */
#define DVP_CH_REF_ID_EN		BIT(0)
#define DVP_CH_REF_ID_CH(ch, v)		((v) << (4 + (ch) * 4))
#define DVP_CH_DEFAULT_REF_ID \
	(DVP_CH_REF_ID_CH(0, 0) | DVP_CH_REF_ID_CH(1, 1) | \
	 DVP_CH_REF_ID_CH(2, 2) | DVP_CH_REF_ID_CH(3, 3) | DVP_CH_REF_ID_EN)

#endif /* CONFIG_VIDEO_ARTINCHIP_DVP_V21 */

/* The field definition of DVP_IRQ */
#ifndef CONFIG_VIDEO_ARTINCHIP_DVP_V20
#define DVP_IRQ_FRAME_CLOSE_DONE	BIT(9)
#define DVP_IRQ_DVP_CLOSE_DONE		BIT(8)
#endif
#define DVP_IRQ_UPDATE_DONE		BIT(7)
#define DVP_IRQ_XY_CODE_ERR		BIT(6)
#define DVP_IRQ_IN_VER_CHG		BIT(5)
#define DVP_IRQ_IN_HOR_CHG		BIT(4)
#define DVP_IRQ_BUF_FULL		BIT(3)
#define DVP_IRQ_HNUM			BIT(2)
#define DVP_IRQ_FRAME_DONE		BIT(1)
#define DVP_IRQ_CAP_DONE		BIT(0)
#define DVP_IRQ_CARED		(DVP_IRQ_XY_CODE_ERR | \
				 DVP_IRQ_IN_VER_CHG | \
				 DVP_IRQ_IN_HOR_CHG | \
				 DVP_IRQ_BUF_FULL | \
				 DVP_IRQ_HNUM | \
				 DVP_IRQ_FRAME_DONE)

#define DVP_IRQ_CFG_HNUM_MASK		GENMASK(30, 16)
#define DVP_IRQ_CFG_HNUM_SHIFT		16

#define DVP_IN_CFG_FILED_POL_ACTIVE_LOW		BIT(3)
#define DVP_IN_CFG_VSYNC_POL_FALLING		BIT(2)
#define DVP_IN_CFG_HREF_POL_ACTIVE_HIGH		BIT(1)
#define DVP_IN_CFG_PCLK_POL_FALLING		BIT(0)

/* The field definition of DVP_IN_HOR_SIZE */
#define DVP_IN_HOR_SIZE_IN_HOR_MASK             GENMASK(30, 16)
#define DVP_IN_HOR_SIZE_IN_HOR_SHIFT            (16)
#define DVP_IN_HOR_SIZE_XY_CODE_ERR_MASK        GENMASK(15, 8)
#define DVP_IN_HOR_SIZE_XY_CODE_ERR_SHIFT       (8)
#define DVP_IN_HOR_SIZE_XY_CODE_MASK            GENMASK(7, 0)
#define DVP_IN_HOR_SIZE_XY_CODE_SHIFT           (0)
#define DVP_IN_HOR_SIZE_XY_CODE_F		BIT(6)

/* The field definition of DVP_IN_VER_SIZE */
#define DVP_IN_VER_SIZE_IN_VER_MASK             GENMASK(30, 16)
#define DVP_IN_VER_SIZE_IN_VER_SHIFT            (16)
#define DVP_IN_VER_SIZE_CURR_FILED              BIT(15)
#define DVP_IN_VER_SIZE_CURR_VER_MASK           GENMASK(14, 0)
#define DVP_IN_VER_SIZE_CURR_VER_SHIFT          (0)

#define DVP_OUT_HOR_NUM(w, b, s)	((((w) + (s)) * (b) - 1) << 16 | (s))
#define DVP_OUT_HOR_NUM_YUV(w, s)	DVP_OUT_HOR_NUM(w, 2, s)
#define DVP_OUT_HOR_NUM_RGB24(w, s)	DVP_OUT_HOR_NUM(w, 1, s)
#define DVP_OUT_VER_NUM(h, s)		((((h) + (s)) - 1) << 16 | (s))

#define DVP_OUT_ADDR_BUF(ch, plane)	(plane ? DVP_OUT_ADDR_BUF1(ch) \
						: DVP_OUT_ADDR_BUF0(ch))

#define DVP_OUT_VIDEO_CTL		BIT(31)
#define DVP_OUT_FRA_NUM_MASK		GENMASK(13, 0)

/* The field definition of DVP_QOS_CFG */
#define DVP_QOS_QOS2(v)			((v) << 28)
#define DVP_QOS_QOS2_MASK		GENMASK(31, 28)
#define DVP_QOS_QOS1(v)			((v) << 24)
#define DVP_QOS_QOS1_MASK		GENMASK(27, 24)
#define DVP_QOS_QOS0(v)			((v) << 20)
#define DVP_QOS_QOS0_MASK		GENMASK(23, 20)
#define DVP_QOS_LVL1(v)			((v) << 10)
#define DVP_QOS_LVL1_MASK		GENMASK(19, 10)
#define DVP_QOS_LVL0(v)			((v))
#define DVP_QOS_LVL0_MASK		GENMASK(9, 0)

#define DVP_OUT_CTL_CAP_OFF_IMMEDIATELY	BIT(1)
#define DVP_OUT_CTL_CAP_ON		BIT(0)

enum dvp_input {
	DVP_IN_RAW = 0,
	DVP_IN_YUV422,
	DVP_IN_BT656,
	DVP_IN_BT1120_16,
	DVP_IN_BT1120_8_MIX,
	DVP_IN_BT1120_8_SEP,
	DVP_IN_RGB888
};

/* dvp_in_data_mapping */
#define DVP_IN_RGB24			0
#define DVP_IN_BGR24			1
#define DVP_IN_YUV_BIT0_7		0
#define DVP_IN_YUV_BIT8_15		1
#define DVP_IN_YUV_BIT16_23		2
#define DVP_IN_BT1120_10BIT_BIT0_9	0
#define DVP_IN_BT1120_10BIT_BIT14_23	1
#define DVP_IN_BT1120_16BIT_BIT0_15_YC	0
#define DVP_IN_BT1120_16BIT_BIT0_15_CY	1
#define DVP_IN_BT1120_16BIT_BIT8_23_YC	2
#define DVP_IN_BT1120_16BIT_BIT8_23_CY	3

enum dvp_output {
	DVP_OUT_RAW_PASSTHROUGH = 0,
	DVP_OUT_YUV422_COMBINED_NV16,
	DVP_OUT_YUV420_COMBINED_NV12,
};

enum dvp_input_yuv_seq {
	DVP_YUV_DATA_SEQ_YUYV	= 0,
	DVP_YUV_DATA_SEQ_YVYU	= 1,
	DVP_YUV_DATA_SEQ_UYVY	= 2,
	DVP_YUV_DATA_SEQ_VYUY	= 3,
};

enum dvp_input_chan_sel {
	DVP_IN_CHAN_1 = 0,
	DVP_IN_CHAN_2,
	DVP_IN_CHAN_4
};

enum dvp_capture_mode {
	DVP_CAPTURE_PICTURE = 0,
	DVP_CAPTURE_VIDEO = 1
};

enum dvp_subdev_pads {
	DVP_SUBDEV_SINK = 0,
	DVP_SUBDEV_SOURCE1,
	DVP_SUBDEV_SOURCE2,
	DVP_SUBDEV_SOURCE3,
	DVP_SUBDEV_SOURCE4,
	DVP_SUBDEV_PAD_NUM,
};

enum dvp_cap_path {
	DVP_CAP_PATH_DLL = 0,
	DVP_CAP_PATH_OVERSAMPLING,
	DVP_CAP_PATH_DELAY_CHAIN,
	DVP_CAP_PATH_NORMAL,
};

extern const struct v4l2_subdev_ops aic_dvp_subdev_ops;

/**
 * Save the configuration information for DVP controller.
 */
struct aic_dvp_config {
	/* Input format */
	enum dvp_input		input;
	enum dvp_input_yuv_seq	input_seq;
	enum v4l2_field		field;
	int			field_active;
	bool			ddr_mode;

	/* Output format */
	enum dvp_output		output;
	u32			width;
	u32			height;
	u32			stride[DVP_MAX_PLANE];
	u32			sizeimage[DVP_MAX_PLANE];
};

struct aic_dvp_stat {
	u32		sequence;
	u32		done;
	u32		update;
	u32		no_buf;
	u32		bad_cur;
	u32		bad_next;
	u32		not_active;
	u32		drop;
	u32		ver_chg;
	u32		hor_chg;
	u32		full;
	u32		xy_code_err;
	bool		need_skip;
	unsigned long	timestamp; // tick of previous show
};

struct aic_dvp_vdev {
	struct video_device	vdev;
	struct media_pad	vdev_pad;
	struct aic_dvp		*dvp;
	u32			ch;

	struct vb2_v4l2_buffer	*vbuf[DVP_MAX_BUF];

	/* Videobuf2 */
	struct vb2_queue	queue;
	struct list_head	buf_list;
	spinlock_t		qlock;

	struct mutex		lock;
	struct aic_dvp_stat	stat;

	bool			streaming;
	bool			recv_first_top;
	struct completion	finished;
};

struct aic_dvp {
	struct device			*dev;
	void __iomem			*regs;
	struct clk			*clk;
	struct reset_control		*rst;
	u32				clk_rate;
	bool				is_lvds_input;
	int				irq;
	int				ch_num;
	u32				frame_offset;

	struct aic_dvp_config		cfg; /* The configuration of DVP HW */
	struct v4l2_mbus_config_parallel bus; /* The format of input data */
	struct v4l2_pix_format_mplane	fmt; /* The format of output data */

	/* Main Device */
	struct v4l2_device		v4l2;
	struct media_device		mdev;

	struct aic_dvp_vdev		*dvp_vdev[DVP_MAX_CH_NUM];

	/* Local subdev */
	struct v4l2_subdev		subdev;
	struct media_pad		subdev_pads[DVP_SUBDEV_PAD_NUM];
	struct v4l2_mbus_framefmt	subdev_fmt;

	/* V4L2 Async variables */
	struct v4l2_async_connection	asd;
	struct v4l2_async_notifier	notifier;
	struct v4l2_subdev		*sensor_subdev;
	int				sensor_pad;

	struct mutex			lock;
	u32				ref_cnt;
	u32				stream_cnt;
};

struct aic_dvp_buf {
	struct vb2_v4l2_buffer	vb;
	struct list_head	list;
	dma_addr_t		paddr[DVP_MAX_PLANE];
	bool			dvp_using;
};

/* Some API of DVP video buffer, Defined in aic_dvp_buf.c */
irqreturn_t aic_dvp_isr(int irq, void *data);
int  aic_dvp_buf_register(struct aic_dvp *dvp, u32 ch);
void aic_dvp_buf_unregister(struct aic_dvp *dvp, u32 ch);
void aic_dvp_wait_streaming(struct aic_dvp_vdev *dvp_vdev);

/* Some API of DVP video device, Defined in aic_dvp_video.c */
int  aic_dvp_video_register(struct aic_dvp *dvp, u32 ch);

/* Some API of DVP register, Defined in aic_dvp_hw.c */
void aic_dvp_enable(struct aic_dvp *dvp, int enable);
void aic_dvp_clr_fifo(struct aic_dvp *dvp);
void aic_dvp_capture_start(struct aic_dvp *dvp, u32 ch);
void aic_dvp_capture_stop(struct aic_dvp *dvp, u32 ch);
int  aic_dvp_clr_int(struct aic_dvp *dvp, u32 ch);
void aic_dvp_enable_int(struct aic_dvp *dvp, u32 ch, int enable);
bool aic_dvp_is_enable(struct aic_dvp *dvp, u32 ch);
void aic_dvp_set_pol(struct aic_dvp *dvp, u32 ch);
void aic_dvp_set_cfg(struct aic_dvp *dvp);
void aic_dvp_set_size(struct aic_dvp *dvp, u32 ch);
void aic_dvp_update_buf_addr(struct aic_dvp *dvp, u32 ch,
			     struct aic_dvp_buf *buf, u32 offset);
void aic_dvp_update_ctl(struct aic_dvp *dvp, u32 ch);
void hal_dvp_record_mode(struct aic_dvp *dvp, u32 ch);
u32  aic_dvp_get_current_xy(struct aic_dvp *dvp, u32 ch);
u32  aic_dvp_is_top_field(u32 ch);
u32  aic_dvp_is_bottom_field(u32 ch);
void aic_dvp_field_tag_clr(u32 ch);

#endif /* _AIC_DVP_H_ */
