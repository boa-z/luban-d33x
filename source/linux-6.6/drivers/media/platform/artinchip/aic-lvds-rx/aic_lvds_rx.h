/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Define the register and struct for ArtInChip LVDS Rx controller.
 *
 * Copyright (C) 2023-2026 ArtInChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#ifndef _ARTINCHIP_LVDS_RX_H_
#define _ARTINCHIP_LVDS_RX_H_

#include <linux/bits.h>
#include <linux/io.h>
#include <linux/mutex.h>
#include <linux/spinlock.h>

#include <media/media-device.h>
#include <media/v4l2-async.h>
#include <media/v4l2-dev.h>
#include <media/v4l2-device.h>
#include <media/v4l2-fwnode.h>
#include <media/videobuf2-core.h>
#include <media/videobuf2-v4l2.h>

#include "aic_lvds_rx_of.h"

#define LVDS_RX_NAME		"aic-lvds-rx"

#define LVDS_RX_MAX_BUF		3
#define LVDS_RX_MIN_BUF		2
#define LVDS_RX_MAX_HEIGHT	4096U
#define LVDS_RX_MAX_WIDTH	4096U

/* WB controller global registers */
#define LVDS_RX_CTL				0x000
#define LVDS_RX_CHL_IRQ_STA			0x004

/* Per-channel registers: ch=0 -> offset 0x100, ch=1 -> offset 0x200 */
#define LVDS_RX_CH_BASE(ch)			(0x100 * ((ch) + 1))

#define LVDS_RX_IRQ_EN(ch)			(LVDS_RX_CH_BASE(ch) + 0x00)
#define LVDS_RX_IRQ_STA(ch)			(LVDS_RX_CH_BASE(ch) + 0x04)
#define LVDS_RX_IRQ_CFG(ch)			(LVDS_RX_CH_BASE(ch) + 0x08)
#define LVDS_RX_IN_CFG(ch)			(LVDS_RX_CH_BASE(ch) + 0x0C)
#define LVDS_RX_IN_HOR_SIZE(ch)			(LVDS_RX_CH_BASE(ch) + 0x10)
#define LVDS_RX_IN_VER_SIZE(ch)			(LVDS_RX_CH_BASE(ch) + 0x14)
#define LVDS_RX_OUT_HOR_SIZE(ch)		(LVDS_RX_CH_BASE(ch) + 0x20)
#define LVDS_RX_OUT_VER_SIZE(ch)		(LVDS_RX_CH_BASE(ch) + 0x28)
#define LVDS_RX_OUT_FRA_NUM(ch)			(LVDS_RX_CH_BASE(ch) + 0x30)
#define LVDS_RX_CURRENT_FRAME(ch)		(LVDS_RX_CH_BASE(ch) + 0x34)
#define LVDS_RX_OUT_CTL(ch)			(LVDS_RX_CH_BASE(ch) + 0x38)
#define LVDS_RX_UPDATE_CTL(ch)			(LVDS_RX_CH_BASE(ch) + 0x3C)
#define LVDS_RX_OUT_ADDR_BUF(ch)		(LVDS_RX_CH_BASE(ch) + 0x40)
#define LVDS_RX_READ_ADDR(ch)			(LVDS_RX_CH_BASE(ch) + 0x48)
#define LVDS_RX_OUT_LINE_STRIDE(ch)		(LVDS_RX_CH_BASE(ch) + 0x50)
#define LVDS_RX_OUT_ADDR_BUF_SHA(ch)		(LVDS_RX_CH_BASE(ch) + 0x58)
#define LVDS_RX_OUT_LINE_STRIDE_SHA(ch)		(LVDS_RX_CH_BASE(ch) + 0x60)

/* Global configuration registers */
#define LVDS_RX_QOS_CFG				0x1B8
#define LVDS_RX_AXI_CFG				0x1BC
#define LVDS_RX_DEBUG_SEL			0xFF0
#define LVDS_RX_DEBUG				0xFF4
#define LVDS_RX_VERSION				0xFFC

/* The field definition of LVDS_RX_CTL */
#define LVDS_RX_CTL_INIT_THR(v)			((u32)(v) << 24)
#define LVDS_RX_CTL_INIT_THR_MASK		GENMASK(31, 24)
#define LVDS_RX_CTL_CH1_RGB_ORDER		BIT(17)
#define LVDS_RX_CTL_CH0_RGB_ORDER		BIT(16)
#define LVDS_RX_CTL_CH1_INDEX			BIT(13)
#define LVDS_RX_CTL_CH0_INDEX			BIT(12)
#define LVDS_RX_CTL_DUAL_LINK_SWAP		BIT(11)
#define LVDS_RX_CTL_DUAL_LINK_EN		BIT(10)
#define LVDS_RX_CTL_LVDS1_RX_EN			BIT(9)
#define LVDS_RX_CTL_LVDS0_RX_EN			BIT(8)
#define LVDS_RX_CTL_CLR_MODE			BIT(7)
#define LVDS_RX_CTL_AXI_RESP_EN			BIT(6)
#define LVDS_RX_CTL_CAP_IFULL_EN		BIT(5)
#define LVDS_RX_CTL_GCLK_BPS			BIT(4)
#define LVDS_RX_CTL_VIDEO_CONTINUE_EN		BIT(3)
#define LVDS_RX_CTL_FALSE_FRAME_EN		BIT(2)
#define LVDS_RX_CTL_CLR				BIT(1)
#define LVDS_RX_CTL_EN				BIT(0)

/* The field definition of LVDS_RX_IRQ */
#define LVDS_RX_IRQ_FRAME_CLOSE_DONE		BIT(9)
#define LVDS_RX_IRQ_LVDS_RX_CLOSE_DONE		BIT(8)
#define LVDS_RX_IRQ_UPDATE_DONE			BIT(7)
#define LVDS_RX_IRQ_IN_VER_CHG			BIT(5)
#define LVDS_RX_IRQ_IN_HOR_CHG			BIT(4)
#define LVDS_RX_IRQ_BUF_FULL			BIT(3)
#define LVDS_RX_IRQ_HNUM			BIT(2)
#define LVDS_RX_IRQ_FRA_DONE			BIT(1)
#define LVDS_RX_IRQ_CAP_DONE			BIT(0)

#define LVDS_RX_IRQ_CFG_HNUM_MASK		GENMASK(30, 16)
#define LVDS_RX_IRQ_CFG_HNUM_SHIFT		16

/* The field definition of LVDS_RX_IN_CFG */
#define LVDS_RX_IN_CFG_VSYNC_POL_FALLING	BIT(2)
#define LVDS_RX_IN_CFG_HREF_POL_ACTIVE_HIGH	BIT(1)
#define LVDS_RX_IN_CFG_PCLK_POL_FALLING		BIT(0)

/* The field definition of LVDS_RX_IN_HOR_SIZE */
#define LVDS_RX_IN_HOR_SIZE_IN_HOR_MASK		GENMASK(30, 16)
#define LVDS_RX_IN_HOR_SIZE_IN_HOR_SHIFT	(16)

/* The field definition of LVDS_RX_IN_VER_SIZE */
#define LVDS_RX_IN_VER_SIZE_IN_VER_MASK		GENMASK(30, 16)
#define LVDS_RX_IN_VER_SIZE_IN_VER_SHIFT	(16)
#define LVDS_RX_IN_VER_SIZE_CURR_VER_MASK	GENMASK(14, 0)
#define LVDS_RX_IN_VER_SIZE_CURR_VER_SHIFT	(0)

/* The field definition of LVDS_RX_OUT_HOR_SIZE */
#define LVDS_RX_OUT_HOR_NUM(w)			(((w) - 1) << 16)
#define LVDS_RX_OUT_HOR_BEG(v)			((v) & GENMASK(13, 0))

/* The field definition of LVDS_RX_OUT_VER_SIZE */
#define LVDS_RX_OUT_VER_NUM(h)			(((h) - 1) << 16)
#define LVDS_RX_OUT_VER_BEG(v)			((v) & GENMASK(13, 0))

/* The field definition of LVDS_RX_OUT_FRA_NUM */
#define LVDS_RX_OUT_VIDEO_CTL			BIT(31)
#define LVDS_RX_OUT_FRA_NUM_MASK			GENMASK(29, 16)
#define LVDS_RX_OUT_FRA_BEG_MASK			GENMASK(13, 0)

/* The field definition of LVDS_RX_OUT_CTL */
#define LVDS_RX_OUT_CTL_CAP_OFF_IMMEDIATELY	BIT(1)
#define LVDS_RX_OUT_CTL_CAP_ON			BIT(0)

/* The field definition of LVDS_RX_QOS_CFG */
#define LVDS_RX_QOS2_MASK			GENMASK(31, 28)
#define LVDS_RX_QOS2_SHIFT			(28)
#define LVDS_RX_QOS1_MASK			GENMASK(27, 24)
#define LVDS_RX_QOS1_SHIFT			(24)
#define LVDS_RX_QOS0_MASK			GENMASK(23, 20)
#define LVDS_RX_QOS0_SHIFT			(20)
#define LVDS_RX_QOS_LVL1_MASK			GENMASK(19, 10)
#define LVDS_RX_QOS_LVL1_SHIFT			(10)
#define LVDS_RX_QOS_LVL0_MASK			GENMASK(9, 0)
#define LVDS_RX_QOS_LVL0_SHIFT			(0)

enum lvds_rx_subdev_pads {
	LVDS_RX_SUBDEV_SINK = 0,
	LVDS_RX_SUBDEV_SOURCE,
	LVDS_RX_SUBDEV_PAD_NUM,
};

/* R/B order of the captured buffer */
enum lvds_rx_rgb_order {
	LVDS_RX_ORDER_RGB	= 0,
	LVDS_RX_ORDER_BGR	= 1,
};

/**
 * struct aic_lvds_rx_stat - capture statistics for debugging
 * @sequence:	total frames received (FRA_DONE events)
 * @done:	frames delivered to userspace
 * @update:	successful buffer preloads
 * @no_buf:	frames overwritten in the retained buffer because no successor
 *		was preloaded
 * @full:	buffer-full error events
 * @ver_chg:	input line number change events
 * @hor_chg:	input line length change events
 * @drain_timeouts: stop waits that hit the drain timeout
 * @start_tick:	jiffies when the statistics started
 * @prev_err_sum: error count of the previous report
 * @timestamp:	jiffies of the previous stat print
 */
struct aic_lvds_rx_stat {
	u32		sequence;
	u32		done;
	u32		update;
	u32		no_buf;
	u32		full;
	u32		ver_chg;
	u32		hor_chg;
	u32		drain_timeouts;
	unsigned long	start_tick;
	u64		prev_err_sum;
	unsigned long	timestamp;
};

/**
 * enum lvds_rx_power_state - controller power state
 * @LVDS_RX_POWER_OFF:	controller is off; probe, system resume and open()
 *			call hw_enable()
 * @LVDS_RX_POWER_ON:	controller is on; each link tracks its stream in
 *			link->state
 */
enum lvds_rx_power_state {
	LVDS_RX_POWER_OFF = 0,
	LVDS_RX_POWER_ON,
};

/**
 * enum lvds_rx_link_state - capture path stream state
 * @LVDS_RX_LINK_IDLE:		powered, no frame is delivered
 * @LVDS_RX_LINK_STREAMING:	frames are being delivered
 * @LVDS_RX_LINK_STOPPING:	hardware stopped, the engine is still draining
 */
enum lvds_rx_link_state {
	LVDS_RX_LINK_IDLE = 0,
	LVDS_RX_LINK_STREAMING,
	LVDS_RX_LINK_STOPPING,
};

/**
 * struct aic_lvds_rx_link - one LVDS link: a register block and its capture path
 *
 * The controller has one register block per LVDS link and every block is
 * described here. The array index in aic_lvds_rx.link is the physical link
 * number (ch): it selects the CH register block, the PHY and the pols mask.
 * The video/subdev index is separate; see lvds_rx_get_video_ch().
 *
 * @phy:	LVDS TRX PHY of this link (generic PHY framework)
 * @mode:	LVDS input format ("data-mapping"), written into the PHY
 * @pixclk:	pixel clock in Hz ("clock-frequency"); the per-lane line clock
 *		is derived from it and from the link mode
 * @pols:	differential P/N inversion mask of this link ("artinchip,pols"):
 *		bits 0..3 invert data lanes D0..D3, bit 4 inverts the clock
 *		lane; a missing value means no inversion
 * @in_use:	this link is described by the device tree and receives data
 * @rgb_order:	R/B order of the buffer (LVDS_RX_CTL.CHn_RGB_ORDER)
 * @fmt:	V4L2 pixel format and the source of the OUT_*_SIZE and
 *		OUT_LINE_STRIDE register values
 *
 * When this block owns a capture path (lvds_rx_owns_video()) it also carries:
 *
 * @subdev:	V4L2 subdev (bridge), with a sink and a source pad
 * @subdev_pads: subdev pads
 * @subdev_fmt:	subdev mbus format, protected by @qlock
 * @vdev:		video device node
 * @vdev_pad:	video device pad
 * @queue:		vb2 queue
 * @buf_list:	list of queued buffers
 * @qlock:		protects the buffer list, the statistics, the
 *			per-link stream state and @subdev_fmt
 * @vbuf:		array of active vb2 buffers
 * @lock:		protects control access; identical to @queue.lock and
 *			@vdev.lock.  The runtime PM callbacks never take it:
 *			open() holds it while calling pm_runtime_resume_and_get(),
 *			which can run the resume callback in the same context.
 * @sequence:	frame sequence counter, handed to userspace
 * @state:	stream state; only STREAMING delivers frames.  All accesses
 *		are under @qlock: the queue mutex holder writes it, the
 *		interrupt handler and the PM busy checks read it
 * @stat:		capture statistics for debugging
 * @lvds:		back-pointer to the controller
 */
struct aic_lvds_rx_link {
	/* Per-link hardware state */
	struct phy			*phy;
	int				mode;	/* 0: VESA_24, 1: JEIDA_24, 2: JEIDA_18 */
	u32				pixclk;	/* RX pixel clock (Hz) for PHY delay tune */
	u32				pols;
	bool				in_use;
	enum lvds_rx_rgb_order		rgb_order;
	struct v4l2_pix_format_mplane	fmt;

	/* Capture path (only when lvds_rx_owns_video() is true) */
	/* Media/V4L2 */
	struct video_device		vdev;
	struct media_pad		vdev_pad;
	struct v4l2_subdev		subdev;
	struct media_pad		subdev_pads[LVDS_RX_SUBDEV_PAD_NUM];
	struct v4l2_mbus_framefmt	subdev_fmt;

	/* Videobuf2 */
	struct vb2_queue		queue;
	struct list_head		buf_list;
	spinlock_t			qlock;	/* list, stats, state, subdev fmt */
	struct vb2_v4l2_buffer		*vbuf[LVDS_RX_MAX_BUF];
	struct mutex			lock;	/* = queue.lock = vdev.lock */
	unsigned int			sequence;
	enum lvds_rx_link_state		state;
	struct aic_lvds_rx_stat		stat;

	struct aic_lvds_rx		*lvds;
};

/**
 * struct aic_lvds_rx - LVDS RX device (PHY + embedded WB controller)
 *
 * @dev:	platform device
 * @regs:	WB controller register base (mapped)
 * @clk_wb:	WB controller clock
 * @rst_wb:	WB controller reset
 * @clk_rate:	configured clock rate in Hz
 * @irq:	WB controller interrupt number
 *
 * @link:	per-link state, indexed by the link number: the DT "reg" of
 *		the lvds-rx-channel child
 * @link_mode:	link arrangement: single-link, double-link (two links, one
 *		image each) or dual-link (two links, one image split in half)
 * @link_swap:	"artinchip,link-swap" from the device tree, normalized to
 *		0 or 1; 0 when absent.  In double-link mode it changes
 *		which video node and subdev use each physical link;
 *		registers, PHY and pols stay with the physical link.  In
 *		dual-link mode it sets LVDS_RX_CTL_DUAL_LINK_SWAP.
 *		Single-link mode warns and ignores it.
 *
 * @v4l2:	V4L2 device
 * @mdev:	media device
 * @power_state:	controller power state.  hw_enable() and hw_disable()
 *		read and write it under @power_lock; start_streaming() reads
 *		it under @power_lock.  Process context only.
 * @power_lock:	serialises the controller power transitions, so two links
 *		cannot power the controller up or down concurrently
 * @hw_lock:	serialises the read-modify-write of the controller-global
 *		registers and protects link->rgb_order.  The interrupt
 *		handler takes it while holding link->qlock, never in the
 *		opposite order.
 */
struct aic_lvds_rx {
	struct device			*dev;
	void __iomem			*regs;
	struct clk			*clk_wb;
	struct reset_control		*rst_wb;
	u32				clk_rate;
	int				irq;

	struct aic_lvds_rx_link		link[LVDS_RX_MAX_CH];
	u32				link_mode;
	u32				link_swap;

	struct v4l2_device		v4l2;
	struct media_device		mdev;
	enum lvds_rx_power_state	power_state;
	struct mutex			power_lock;	/* serialises power transitions */
	spinlock_t			hw_lock;	/* the controller-global registers */
};

/*
 * Derived per-link state
 *
 * Two channel sets are computed from the stored in_use flags and the
 * controller-wide link mode:
 *   - links that receive data (in_use) pick the hardware;
 *   - blocks that own a video node (lvds_rx_owns_video()) pick V4L2.
 * They differ only in dual-link mode, where both links receive one image
 * but only CH0 owns it.  lvds_rx_image_blocks() converts between them.
 */

/* Register block index of a link: the array index is the block index */
static inline u32 lvds_rx_index(const struct aic_lvds_rx_link *link)
{
	return link - link->lvds->link;
}

/* The links that are receiving data: bit N <=> aic_lvds_rx.link[N].in_use */
static inline u32 lvds_rx_link_mask(const struct aic_lvds_rx *lvds)
{
	u32 mask = 0;
	u32 ch;

	for (ch = 0; ch < LVDS_RX_MAX_CH; ch++)
		if (lvds->link[ch].in_use)
			mask |= BIT(ch);

	return mask;
}

/*
 * The register blocks carrying one image: the return value is a bit mask,
 * bit N <=> block N.
 *
 * The controller has one register block per LVDS link, so a normal image needs
 * only its own block.  In dual-link mode its two halves travel on separate
 * links and every block of the image needs the same OUT_*_SIZE and
 * OUT_LINE_STRIDE values.
 */
static inline u32 lvds_rx_image_blocks(const struct aic_lvds_rx *lvds, u32 ch)
{
	return (lvds->link_mode == LVDS_RX_DUAL_LINK) ?
	       lvds_rx_link_mask(lvds) : BIT(ch);
}

/* Whether this block owns a video node.  Implies in_use: a block that is not
 * receiving cannot own one, and in dual-link mode the hardware assigns the
 * single capture path to CH0, so the second block owns none either.
 */
static inline bool lvds_rx_owns_video(const struct aic_lvds_rx *lvds, u32 ch)
{
	return lvds->link[ch].in_use &&
	       (lvds->link_mode != LVDS_RX_DUAL_LINK || ch == 0);
}

/* True when link-swap is set in dual-link mode: the two links arrive in
 * the opposite order.
 */
static inline bool lvds_rx_is_half_swapped(const struct aic_lvds_rx *lvds)
{
	return lvds->link_swap && lvds->link_mode == LVDS_RX_DUAL_LINK;
}

static inline u32 lvds_rx_get_video_count(const struct aic_lvds_rx *lvds)
{
	return (lvds->link_mode == LVDS_RX_DOUBLE_LINK) ? 2 : 1;
}

static inline u32 lvds_rx_get_video_ch(const struct aic_lvds_rx *lvds,
				       u32 video_idx)
{
	if (lvds->link_mode == LVDS_RX_DUAL_LINK)
		return 0;
	if (lvds->link_mode == LVDS_RX_SINGLE_LINK)
		return lvds->link[0].in_use ? 0 : 1;
	return video_idx ^ lvds->link_swap;
}

/**
 * struct aic_lvds_rx_buf - LVDS RX video buffer (single-plane RGB888)
 * @vb:		vb2 v4l2 buffer
 * @list:	list entry in buf_list
 * @paddr:	DMA address of the buffer
 * @lvds_using: whether the buffer address has been loaded into HW (current
 *		or next frame target)
 */
struct aic_lvds_rx_buf {
	struct vb2_v4l2_buffer	vb;
	struct list_head	list;
	dma_addr_t		paddr;
	bool			lvds_using;
};

/* API defined in aic_lvds_rx.c */
int  aic_lvds_rx_hw_enable(struct aic_lvds_rx *lvds);

/* API defined in aic_lvds_rx_buf.c */
irqreturn_t aic_lvds_rx_isr(int irq, void *data);
int  aic_lvds_rx_buf_register(struct aic_lvds_rx *lvds, u32 video_idx, u32 ch);
void aic_lvds_rx_buf_unregister(struct aic_lvds_rx *lvds, u32 ch);

/* API defined in aic_lvds_rx_video.c */
int  aic_lvds_rx_video_register(struct aic_lvds_rx *lvds, u32 video_idx, u32 ch);

/* API defined in aic_lvds_rx_hw.c */
u32  aic_lvds_rx_read_addr(struct aic_lvds_rx *lvds, u32 ch);
u32  aic_lvds_rx_current_frame(struct aic_lvds_rx *lvds, u32 ch);
void aic_lvds_rx_enable(struct aic_lvds_rx *lvds, int enable);
void aic_lvds_rx_input_enable(struct aic_lvds_rx *lvds, u32 ch, int enable);
void aic_lvds_rx_capture_start(struct aic_lvds_rx *lvds, u32 ch);
void aic_lvds_rx_capture_stop(struct aic_lvds_rx *lvds, u32 ch);
void aic_lvds_rx_clr_fifo(struct aic_lvds_rx *lvds);
int  aic_lvds_rx_clr_int(struct aic_lvds_rx *lvds, u32 ch);
void aic_lvds_rx_enable_int(struct aic_lvds_rx *lvds, u32 ch, int enable);
void aic_lvds_rx_set_pol(struct aic_lvds_rx *lvds, u32 ch);
void aic_lvds_rx_set_cfg(struct aic_lvds_rx *lvds);
void aic_lvds_rx_qos_set(struct aic_lvds_rx *lvds);
int  aic_lvds_rx_set_size(struct aic_lvds_rx *lvds, u32 ch);
int  aic_lvds_rx_update_buf_addr(struct aic_lvds_rx *lvds, u32 ch,
				 struct aic_lvds_rx_buf *buf);
void aic_lvds_rx_update_ctl(struct aic_lvds_rx *lvds, u32 ch);
void aic_lvds_rx_record_mode(struct aic_lvds_rx *lvds, u32 ch);

extern const struct v4l2_subdev_ops aic_lvds_rx_subdev_ops;

#endif /* _ARTINCHIP_LVDS_RX_H_ */
