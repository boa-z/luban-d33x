/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Define the register and struct for ArtInChip CSI controller.
 *
 * Copyright (C) 2020-2025 ArtInChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#ifndef _AIC_CSI_H_
#define _AIC_CSI_H_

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

#define AIC_CSI_NAME		"aic-csi"

/*
 * SYSCFG MIPI_DPHY_CFG register: selects the owner of MIPI D-PHY.
 * bit0  MIPI_DPHY0_SEL: 0 - MIPI_DSI_TX0, 1 - MIPI_CSI
 * bit16 MIPI_DPHY1_SEL: 0 - MIPI_DSI_TX1, 1 - MIPI_DSI_RX
 */
#define SYSCFG_MIPI_DPHY_CFG	0x444
#define MIPI_DPHY0_SEL		BIT(0)

#define CSI_MAX_CH_NUM		1
#define CSI_MAX_VC_NUM		4
#define CSI_MAX_BUF		6
#define CSI_MIN_BUF		3
#define CSI_MAX_PLANE		2
#define CSI_MAX_HEIGHT		4096U
#define CSI_MAX_WIDTH		4096U

enum csi_output_fmt {
	CSI_OUT_NV21_NV61 = 0,
	CSI_OUT_NV12_NV16,
	CSI_OUT_RAW,
};

enum csi_input_fmt {
	CSI_IN_FMT_YUV420_8  = 0x18,
	CSI_IN_FMT_YUV420_10 = 0x19,
	CSI_IN_FMT_YUV422_8  = 0x1E,
	CSI_IN_FMT_YUV422_10 = 0x1F,

	CSI_IN_FMT_RGB565 = 0x22,
	CSI_IN_FMT_RGB888 = 0x24,
	CSI_IN_FMT_RAW8   = 0x2A,
	CSI_IN_FMT_RAW10  = 0x2B,
	CSI_IN_FMT_RAW12  = 0x2C,
	CSI_IN_FMT_RAW14  = 0x2D,
	CSI_IN_FMT_RAW16  = 0x2E,
};

enum csi_subdev_pads {
	CSI_SUBDEV_SINK = 0,
	CSI_SUBDEV_SOURCE,
	CSI_SUBDEV_PAD_NUM,
};

/* The register definition of MIPI_CSI V2.0 */
#define CSI_CTL				(0x000)
#define CSI_IRQ_ST_MAIN			(0x004)
#define CSI_MODE			(0x100)
#define CSI_SOFTRSTN			(0x104)
#define CSI_MEM_FLUSH			(0x108)
#define CSI_ADV_FEATURES		(0x10C)
#define CSI_HSYNC_TIME			(0x110)
#define CSI_HPORCH_TIME			(0x114)
#define CSI_VSYNC_LINES			(0x118)
#define CSI_VPORCH_LINES		(0x11C)
#define CSI_IRQ_ST_PHY_ERR		(0x200)
#define CSI_IRQ_EN_PHY_ERR		(0x204)
#define CSI_IRQ_FORCE_PHY_ERR		(0x208)
#define CSI_PHY_RX			(0x240)
#define CSI_PHY_STOPSTATE		(0x244)
#define CSI_PHY_CAL			(0x248)
#define CSI_SCRAMBLING_EN		(0x300)
#define CSI_SCRAMBLING_SEED1		(0x304)
#define CSI_SCRAMBLING_SEED2		(0x308)
#define CSI_SCRAMBLING_SEED3		(0x30C)
#define CSI_SCRAMBLING_SEED4		(0x310)
#define CSI_WB_CTL			(0x400)
#define CSI_WB_INT_SOURCE		(0x404)
#define CSI_WB_CURRENT_FRAME		(0x438)
#define CSI_WB_CAP_CTL			(0x430)
#define CSI_WB_BASE_YC_H			(0x458)
#define CSI_WB_TIMEOUT			(0x468)
#define CSI_VERSION			(0xFFC)

/* WB register address macros with channel parameter (ignored in V2.0) */
#define CSI_WB_INT_EN(c)		(0x408)
#define CSI_WB_INT_ST(c)		(0x40C)
#define CSI_WB_UPDATE(c)		(0x410)
#define CSI_WB_IMG_HSIZE(c)		(0x420)
#define CSI_WB_IMG_VSIZE(c)		(0x424)
#define CSI_WB_LINE_NUM(c)		(0x428)
#define CSI_WB_FRA_NUM(c)		(0x434)
#define CSI_WB_HOR_SIZE(c)		(0x440)
#define CSI_WB_VER_SIZE(c)		(0x444)
#define CSI_WB_BASE_Y_L(c)		(0x450)
#define CSI_WB_BASE_C_L(c)		(0x454)
#define CSI_WB_STRIDE_Y(c)		(0x460)
#define CSI_WB_STRIDE_C(c)		(0x464)

/* The field definition of CSI_CTL */
#define CSI_CTL_LANES_MASK			GENMASK(17, 16)
#define CSI_CTL_LANES_SHIFT			(16)
#define CSI_CTL_LANES_MAX			(3)
#define CSI_CTL_PHY_RSTZ			BIT(5)
#define CSI_CTL_PHY_SHUTDOWNZ			BIT(4)
#define CSI_CTL_CSI_RESET			BIT(0)
#define CSI_N_LANES_LANES_MAX			CSI_CTL_LANES_MAX

/* The field definition of IRQ_ST_MAIN */
#define CSI_IRQ_ST_MAIN_CSI			BIT(19)
#define CSI_IRQ_ST_MAIN_LINE			BIT(18)
#define CSI_IRQ_ST_MAIN_PKT			BIT(17)
#define CSI_IRQ_ST_MAIN_PHY			BIT(16)
#define CSI_IRQ_ST_MAIN_FRAME_ERR		BIT(6)
#define CSI_IRQ_ST_MAIN_PKT_ERR			BIT(5)
#define CSI_IRQ_ST_MAIN_PHY_ERR			BIT(4)

/* The field definition of CSI_MODE */
#define CSI_MODE_EMBEDDED_DATA			BIT(29)
#define CSI_MODE_CUT_THROUGH			BIT(28)
#define CSI_MODE_MODE				BIT(24)
#define CSI_MODE_DT_MASK			GENMASK(13, 8)
#define CSI_MODE_DT_SHIFT			(8)
#define CSI_MODE_VCID_MASK			GENMASK(5, 4)
#define CSI_MODE_VCID_SHIFT			(4)
#define CSI_MODE_EN				BIT(0)

/* The field definition of CSI_MEM_FLUSH */
#define CSI_MEM_FLUSH_AUTO_FLUSH		BIT(8)
#define CSI_MEM_FLUSH_FLUSH			BIT(0)

/* The field definition of CSI_ADV_FEATURES */
#define CSI_ADV_FEATURES_SYNC_EVENT_MODE	BIT(24)
#define CSI_ADV_FEATURES_FS_CHECK_MODE		BIT(23)
#define CSI_ADV_FEATURES_EMBEDDED_EN		BIT(21)
#define CSI_ADV_FEATURES_BLANKING_EN		BIT(20)
#define CSI_ADV_FEATURES_NULL_EN		BIT(19)
#define CSI_ADV_FEATURES_LINE_START_EN		BIT(18)
#define CSI_ADV_FEATURES_VIDEO_EN		BIT(17)
#define CSI_ADV_FEATURES_LINE_EVENT_SEL_EN	BIT(16)
#define CSI_ADV_FEATURES_DT_MASK		GENMASK(13, 8)
#define CSI_ADV_FEATURES_DT_SHIFT		(8)
#define CSI_ADV_FEATURES_DT_OVERWRITE_EN	BIT(0)

/* The field definition of CSI_HSYNC_TIME */
#define CSI_HSYNC_HLINE_MASK			GENMASK(30, 16)
#define CSI_HSYNC_HLINE_SHIFT			(16)
#define CSI_HSYNC_HSA_MASK			GENMASK(11, 0)
#define CSI_HSYNC_HSA_SHIFT			(0)

/* The field definition of CSI_HPORCH_TIME */
#define CSI_HPORCH_HBP_MASK			GENMASK(27, 16)
#define CSI_HPORCH_HBP_SHIFT			(16)
#define CSI_HPORCH_HFP_MASK			GENMASK(11, 0)
#define CSI_HPORCH_HFP_SHIFT			(0)

/* The field definition of CSI_VSYNC_LINES */
#define CSI_VSYNC_VACTIVE_MASK			GENMASK(29, 16)
#define CSI_VSYNC_VACTIVE_SHIFT			(16)
#define CSI_VSYNC_VSA_MASK			GENMASK(9, 0)
#define CSI_VSYNC_VSA_SHIFT			(0)

/* The field definition of CSI_VPORCH_LINES */
#define CSI_VPORCH_VBP_MASK			GENMASK(25, 16)
#define CSI_VPORCH_VBP_SHIFT			(16)
#define CSI_VPORCH_VFP_MASK			GENMASK(9, 0)
#define CSI_VPORCH_VFP_SHIFT			(0)

/* The field definition of IRQ_ST_PHY_ERR */
#define CSI_IRQ_PHY_ERR_ECC			BIT(24)
#define CSI_IRQ_PHY_ERR_VC_CRC(ch)		(BIT(16) << (ch))
#define CSI_IRQ_PHY_ERR_LANE_START(ch)		(BIT(0) << (ch))

/* The field definition of IRQ_EN_PHY_ERR */
#define CSI_IRQ_EN_PHY_ERR_ECC_EN		BIT(24)
#define CSI_IRQ_EN_PHY_ERR_VC_CRC_EN(ch)	(BIT(16) << (ch))
#define CSI_IRQ_EN_PHY_ERR_LANE_START_EN(ch)	(BIT(0) << (ch))

/* The field definition of SCRAMBLING_SEED1-4 (same as V1.0) */
#define CSI_SCRAMBLING_SEED1_LANE1_MASK		GENMASK(15, 0)
#define CSI_SCRAMBLING_SEED2_LANE2_MASK		GENMASK(15, 0)
#define CSI_SCRAMBLING_SEED3_LANE3_MASK		GENMASK(15, 0)
#define CSI_SCRAMBLING_SEED4_LANE4_MASK		GENMASK(15, 0)

/* The field definition of CSI_WB_CTL */
#define CSI_WB_CTL_AXI_RESP_EN			BIT(16)
#define CSI_WB_CTL_HALT_FORCE_EN		BIT(5)
#define CSI_WB_CTL_VU_MODE			BIT(4)
#define CSI_WB_CTL_WDMA_END_MODE		BIT(3)
#define CSI_WB_CTL_FALSE_FRAME_EN		BIT(2)
#define CSI_WB_CTL_CLR				BIT(1)
#define CSI_WB_CTL_EN				BIT(0)

/* The field definition of WB_INT_SOURCE */
#define CSI_WB_INT_SOURCE_ST(c)			BIT(c)

/* The field definition of WB_INT_EN/STATUS */
#define CSI_WB_INT_CLOSE_DONE			BIT(17)
#define CSI_WB_INT_UPDATE_DONE			BIT(16)
#define CSI_WB_INT_CAPTURE_DONE			BIT(3)
#define CSI_WB_INT_LINEMEET			BIT(2)
#define CSI_WB_INT_TIMEOUT			BIT(1)
#define CSI_WB_INT_FINISH_DONE			BIT(0)
/* Compatibility wrappers for existing code using (c) param */
#define CSI_WB_INT_CH_LINEMEET(c)		CSI_WB_INT_LINEMEET
#define CSI_WB_INT_CH_TIMEOUT(c)		CSI_WB_INT_TIMEOUT
#define CSI_WB_INT_CH_FINISH_DONE(c)		CSI_WB_INT_FINISH_DONE
#define CSI_WB_INT_CARED(c)			(CSI_WB_INT_LINEMEET \
						| CSI_WB_INT_TIMEOUT \
						| CSI_WB_INT_FINISH_DONE)

/* The field definition of WB_CAP_CTL */
#define CSI_WB_CAP_CTL_OFF_FORCE		BIT(1)
#define CSI_WB_CAP_CTL_ON			BIT(0)

/* The field definition of WB_FRA_NUM */
#define CSI_WB_FRA_NUM_WB_VIDEO_CTL		BIT(31)
#define CSI_WB_FRA_NUM_WB_FRA_NUM_MASK		GENMASK(29, 16)
#define CSI_WB_FRA_NUM_WB_FRA_NUM_SHIFT		(16)
#define CSI_WB_FRA_NUM_FRA_BEG_MASK		GENMASK(13, 0)

/* The field definition of WB_HOR/VER_SIZE */
#define CSI_WB_HV_SIZE_NUM_MASK			GENMASK(29, 16)
#define CSI_WB_HV_SIZE_NUM_SHIFT		(16)
#define CSI_WB_HV_SIZE_BEG_MASK			GENMASK(13, 0)
#define CSI_WB_HV_SIZE(size, offset)		((size) << CSI_WB_HV_SIZE_NUM_SHIFT | (offset))

/* The field definition of WB_IMG_HSIZE */
#define CSI_WB_IMG_HSIZE_MASK			GENMASK(15, 0)

/* The field definition of WB_IMG_VSIZE */
#define CSI_WB_IMG_VSIZE_MASK			GENMASK(15, 0)

/* The field definition of WB_LINE_NUM */
#define CSI_WB_LINE_NUM_MASK			GENMASK(15, 0)

/* The field definition of WB_BASE_YC_H */
#define CSI_WB_BASE_C_H_MASK			GENMASK(15, 8)
#define CSI_WB_BASE_C_H_SHIFT			(8)
#define CSI_WB_BASE_Y_H_MASK			GENMASK(7, 0)
#define CSI_WB_BASE_Y_H_SHIFT			(0)

/* The field definition of WB_STRIDE_Y/C */
#define CSI_WB_STRIDE_YC_MASK			GENMASK(15, 0)

/* The field definition of WB_TIMEOUT */
#define CSI_WB_TIMEOUT_MASK			GENMASK(31, 0)


#ifndef MHZ
#define MHZ	(1000 * 1000)
#endif

extern const struct v4l2_subdev_ops aic_csi_subdev_ops;

struct aic_csi_config {
	/* Input format */
	enum csi_input_fmt	input_fmt;
	enum v4l2_field		field;
	u32			data_lanes;
	u32			hmargin;
	u32			vmargin;

	/* Output format */
	enum csi_output_fmt	output_fmt;
	u32			width;
	u32			height;
	u32			stride[CSI_MAX_PLANE];
	u32			sizeimage[CSI_MAX_PLANE];
};

struct aic_csi_stat {
	u32		sequence;
	u32		done;
	u32		update;
	u32		drop;
	u32		no_buf;
	u32		bad_cur;
	u32		bad_next;
	u32		not_active;
	u32		frame_err;
	u32		pkt_fatal;
	u32		pkt_err;
	u32		ipi_err;
	u32		ipi_fifo_of;
	u32		ipi_fifo_uf;
	u32		wb_timeout;
	unsigned long	timestamp; // tick of previous show
};
struct aic_csi_vdev {
	struct video_device	vdev;
	struct media_pad	vdev_pad;
	struct aic_csi		*csi;
	u32			ch;

	struct vb2_v4l2_buffer	*vbuf[CSI_MAX_BUF];

	/* Videobuf2 */
	struct vb2_queue	queue;
	struct list_head	buf_list;
	spinlock_t		qlock;

	struct mutex		lock;
	struct aic_csi_stat	stat;
	bool			streaming;
	struct completion	finished;
};

struct aic_csi {
	/* Device resources */
	struct device			*dev;
	void __iomem			*regs;
	struct clk			*clk;
	struct reset_control		*rst;
	struct regmap			*syscfg; /* SYSCFG regmap, optional */
	s32				irq;
	u32				ch_num;

	struct aic_csi_config		cfg; /* The configuration of CSI HW */
	struct v4l2_pix_format_mplane	fmt; /* The format of output data */

	struct phy			*dphy;
	union phy_configure_opts	dphy_opts;

	/* Main Device */
	struct v4l2_device		v4l2;
	struct media_device		mdev;

	struct aic_csi_vdev		*csi_vdev[CSI_MAX_CH_NUM];

	/* Local subdev */
	struct v4l2_subdev		subdev;
	struct media_pad		subdev_pads[CSI_SUBDEV_PAD_NUM];
	struct v4l2_mbus_framefmt	subdev_fmt;

	/* V4L2 Async variables */
	struct v4l2_async_connection	asd;
	struct v4l2_async_notifier	notifier;
	struct v4l2_subdev		*src_subdev;
	int				src_pad;

	u32				ref_cnt;
};

struct aic_csi_buf {
	struct vb2_v4l2_buffer	vb;
	struct list_head	list;
	dma_addr_t		paddr[CSI_MAX_PLANE];
	bool			hw_using;
};

/* Defined in aic_csi_buf.c */

irqreturn_t aic_csi_isr(int irq, void *data);
int aic_csi_buf_register(struct aic_csi *csi, u32 ch);
void aic_csi_buf_unregister(struct aic_csi *csi, u32 ch);
int aic_csi_video_register(struct aic_csi *csi, u32 ch);
void aic_csi_wait_streaming(struct aic_csi_vdev *csi_cdev);

/* Defined in aic_csi_video.c */

int aic_csi_fmt_to_bpp(enum csi_input_fmt fmt);

/* Some API of register, Defined in aic_csi_hw.c */

void aic_csi_dphy_reset(struct aic_csi *csi);
void aic_csi_dphy_poweron(struct aic_csi *csi);

void aic_csi_reset(struct aic_csi *csi);
void aic_csi_ipi_reset(struct aic_csi *csi);
void aic_csi_ipi_enable(struct aic_csi *csi, bool enable);
void aic_csi_enable(struct aic_csi *csi, bool enable);
void aic_csi_wb_enable(struct aic_csi *csi, bool enable);
void aic_csi_capture_start(struct aic_csi *csi, u32 ch);
void aic_csi_capture_stop(struct aic_csi *csi, u32 ch);
void aic_csi_clr_fifo(struct aic_csi *csi);

int aic_csi_clr_int_main(struct aic_csi *csi);
int aic_csi_clr_int_phy_err(struct aic_csi *csi);
int aic_csi_clr_int_wb(struct aic_csi *csi, u32 ch);

void aic_csi_dphy_enable_int(struct aic_csi *csi, bool enable);
void aic_csi_enable_int(struct aic_csi *csi, u32 ch, bool enable);

void aic_csi_set_pol(struct aic_csi *csi, u32 ch);
void aic_csi_set_cfg(struct aic_csi *csi, u32 ch);
void aic_csi_update_buf_addr(struct aic_csi *csi, u32 ch, struct aic_csi_buf *buf);
void aic_csi_update_ctl(struct aic_csi *csi, u32 ch);

#endif /* _AIC_CSI_H_ */
