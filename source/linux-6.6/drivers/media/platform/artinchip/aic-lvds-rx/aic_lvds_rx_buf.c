// SPDX-License-Identifier: GPL-2.0-only
/*
 * Buffer management and IRQ handler for ArtInChip LVDS Rx V1.0.
 *
 * The V1.0 LVDS Rx embeds a DVP-like writeback controller. This file
 * implements the videobuf2 queue operations, frame-done processing,
 * and the interrupt service routine.
 *
 * Copyright (C) 2023-2026 ArtInChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#include <linux/delay.h>
#include <linux/device.h>
#include <linux/interrupt.h>
#include <linux/jiffies.h>
#include <linux/ktime.h>
#include <linux/list.h>
#include <linux/mutex.h>
#include <linux/spinlock.h>
#include <linux/string.h>
#include <media/videobuf2-dma-contig.h>
#include <media/videobuf2-v4l2.h>

#include "aic_lvds_rx.h"

#define LVDS_RX_FIRST_BUF	0
#define BUF_IS_INVALID(index)	(((index) < 0) || ((index) >= LVDS_RX_MAX_BUF))

#define LVDS_RX_STOP_STABLE_MS		200
#define LVDS_RX_STOP_WARN_MS		500
#define LVDS_RX_STOP_TIMEOUT_MS		1000

static u32 debug;
module_param(debug, uint, 0644);
MODULE_PARM_DESC(debug, "Debug level of LVDS RX driver");

#define LVDS_RX_DBG_BUF		BIT(0)
#define LVDS_RX_DBG_STAT	BIT(1)
#define LVDS_RX_INFO(fmt, args...) \
	do { \
		if (debug & LVDS_RX_DBG_BUF) \
			pr_info(fmt, ##args); \
	} while (0)

static inline struct aic_lvds_rx_buf *
vb2_v4l2_to_lvds_rx_buf(const struct vb2_v4l2_buffer *p)
{
	return container_of(p, struct aic_lvds_rx_buf, vb);
}

static inline struct aic_lvds_rx_buf *
vb2_to_lvds_rx_buf(const struct vb2_buffer *p)
{
	return vb2_v4l2_to_lvds_rx_buf(to_vb2_v4l2_buffer(p));
}

/* ===========================================================================
 * Buffer helpers
 * =========================================================================== */

static int aic_lvds_rx_buf_reload(struct aic_lvds_rx_link *link,
				  struct aic_lvds_rx_buf *buf)
{
	struct aic_lvds_rx *lvds = link->lvds;
	u32 ch = lvds_rx_index(link);
	struct vb2_v4l2_buffer *vb = &buf->vb;
	int index = vb->vb2_buf.index;
	int ret;

	dev_dbg(lvds->dev, "CH%d set buf %d to register", ch, index);
	if (WARN_ON(BUF_IS_INVALID(index) || link->vbuf[index]))
		return -EINVAL;

	link->vbuf[index] = vb;
	ret = aic_lvds_rx_update_buf_addr(lvds, ch, buf);
	if (ret) {
		link->vbuf[index] = NULL;
		return ret;
	}
	aic_lvds_rx_update_ctl(lvds, ch);
	return 0;
}

static void aic_lvds_rx_buf_mark_done(struct aic_lvds_rx_link *link,
				      struct vb2_v4l2_buffer *vb,
				      unsigned int sequence, u32 err)
{
	struct aic_lvds_rx *lvds = link->lvds;
	int index = vb->vb2_buf.index;

	dev_dbg(lvds->dev, "CH%d mark buf %d done", lvds_rx_index(link), index);
	if (!link->vbuf[index]) {
		dev_dbg(lvds->dev, "Buffer %d was empty!\n", index);
		return;
	}

	vb = link->vbuf[index];
	vb->field = V4L2_FIELD_NONE;
	vb->sequence = sequence;
	vb->vb2_buf.timestamp = ktime_get_ns();
	if (err)
		vb2_buffer_done(&vb->vb2_buf, VB2_BUF_STATE_ERROR);
	else
		vb2_buffer_done(&vb->vb2_buf, VB2_BUF_STATE_DONE);

	link->vbuf[index] = NULL;
}

/* ===========================================================================
 * Statistics
 * =========================================================================== */

static void aic_lvds_rx_show_stat(struct aic_lvds_rx_link *link)
{
	struct aic_lvds_rx_stat *cur = &link->stat;
	u32 ch = lvds_rx_index(link);
	u32 thd = 1000;
	u64 err_sum;

	if (link->state != LVDS_RX_LINK_STREAMING)
		return;

	if (debug & LVDS_RX_DBG_STAT)
		thd /= 10;

	if (!cur->start_tick)
		cur->start_tick = jiffies;

	err_sum = cur->no_buf + cur->full + cur->ver_chg + cur->hor_chg;
	if (!err_sum || cur->prev_err_sum == err_sum)
		return;

	if (err_sum % thd && time_is_after_jiffies(cur->timestamp + HZ * thd))
		return;

	pr_warn("[LVDS RX%d][%ld s]: Dn %d, Up %d/%d, Nob %d, Fu %d, Vc %d, Hc %d\n",
		ch, (jiffies - cur->start_tick) / HZ,
		cur->done, cur->sequence, cur->update,
		cur->no_buf, cur->full, cur->ver_chg, cur->hor_chg);
	cur->timestamp = jiffies;
	cur->prev_err_sum = err_sum;
}

/* ===========================================================================
 * Frame processing
 * =========================================================================== */

/*
 * Buffer handoff: keep one buffer for writeback.
 *
 * The head of buf_list is the buffer the writeback engine is writing.  A
 * buffer is handed to userspace only after its successor has been preloaded
 * at this frame's HNUM (next->lvds_using).  Without a preloaded successor the
 * head stays the hardware target: delivering it would let the engine keep
 * writing memory owned by userspace.  In the steady state, addresses are
 * programmed at HNUM only, never at FRA_DONE.
 */
static int aic_lvds_rx_frame_done(struct aic_lvds_rx_link *link, u32 err)
{
	struct aic_lvds_rx_buf *cur_buf, *next_buf;

	/* The stream is being stopped: do not report a frame that may have been
	 * cut mid-way; stop_streaming() hands the buffers back as ERROR.
	 */
	if (link->state != LVDS_RX_LINK_STREAMING)
		return 0;

	if (list_empty(&link->buf_list)) {
		link->stat.no_buf++;
		LVDS_RX_INFO("[LVDS RX] done: No buf available!\n");
		return 0;
	}

	cur_buf = list_first_entry(&link->buf_list, struct aic_lvds_rx_buf,
				   list);
	dev_dbg(link->lvds->dev, "done: cur index %d, lvds_using %d\n",
		cur_buf->vb.vb2_buf.index, cur_buf->lvds_using);

	if (BUF_IS_INVALID(cur_buf->vb.vb2_buf.index)) {
		dev_err(link->lvds->dev, "done: Invalid buf %d\n",
			cur_buf->vb.vb2_buf.index);
		/* Drop it: leaving it at the head of the list would make every
		 * later frame fail the same way and never deliver the buffer.
		 * Do not use aic_lvds_rx_buf_mark_done(): it indexes vbuf[]
		 * with the out-of-range index.
		 */
		cur_buf->lvds_using = false;
		vb2_buffer_done(&cur_buf->vb.vb2_buf, VB2_BUF_STATE_ERROR);
		list_del(&cur_buf->list);
		return -EINVAL;
	}

	/*
	 * Never load an address here: FRA_DONE is the frame boundary and the
	 * hardware may already have started the next frame.  If the head is
	 * not armed, the bookkeeping is broken; keep it rather than handing
	 * userspace a buffer the engine may still write.
	 */
	if (WARN_ON_ONCE(!cur_buf->lvds_using)) {
		link->stat.no_buf++;
		return 0;
	}

	/* No successor: the engine keeps writing this buffer.  Retain it and
	 * count the frame as no_buf: the next frame will overwrite it.
	 */
	if (list_is_last(&cur_buf->list, &link->buf_list)) {
		link->stat.no_buf++;
		dev_dbg(link->lvds->dev, "done: keep buf %d, no successor\n",
			cur_buf->vb.vb2_buf.index);
		return 0;
	}

	next_buf = list_next_entry(cur_buf, list);
	if (!next_buf->lvds_using) {
		link->stat.no_buf++;
		dev_dbg(link->lvds->dev,
			"done: keep buf %d, successor not loaded\n",
			cur_buf->vb.vb2_buf.index);
		return 0;
	}

	list_del(&cur_buf->list);
	aic_lvds_rx_buf_mark_done(link, &cur_buf->vb, link->sequence, err);
	link->sequence++;
	link->stat.done++;

	return 0;
}

static int aic_lvds_rx_update_addr(struct aic_lvds_rx_link *link)
{
	struct aic_lvds_rx_buf *cur_buf, *next_buf;

	if (link->state != LVDS_RX_LINK_STREAMING)
		return 0;

	if (list_empty(&link->buf_list)) {
		LVDS_RX_INFO("[LVDS RX] update: No buf available!\n");
		return -1;
	}

	cur_buf = list_first_entry(&link->buf_list, struct aic_lvds_rx_buf,
				   list);
	dev_dbg(link->lvds->dev, "update: cur index %d, lvds_using %d\n",
		cur_buf->vb.vb2_buf.index, cur_buf->lvds_using);

	if (BUF_IS_INVALID(cur_buf->vb.vb2_buf.index)) {
		dev_err(link->lvds->dev, "update: Cur buf %d is invalid\n",
			cur_buf->vb.vb2_buf.index);
		return -1;
	}

	if (!cur_buf->lvds_using) {
		/* Newly queued buf waits for the frame boundary (FRA_DONE) */
		dev_dbg(link->lvds->dev, "Cur buf%d is not active yet\n",
			cur_buf->vb.vb2_buf.index);
		return -1;
	}

	/* No successor: FRA_DONE retains the head as the hardware target. */
	if (list_is_last(&cur_buf->list, &link->buf_list)) {
		dev_dbg(link->lvds->dev, "update: buf %d is last, retain\n",
			cur_buf->vb.vb2_buf.index);
		return 0;
	}

	next_buf = list_next_entry(cur_buf, list);
	if (!next_buf || BUF_IS_INVALID(next_buf->vb.vb2_buf.index)) {
		dev_err(link->lvds->dev, "update: Next buf is invalid\n");
		return -1;
	}

	dev_dbg(link->lvds->dev, "update: next index %d, lvds_using %d\n",
		next_buf->vb.vb2_buf.index, next_buf->lvds_using);

	if (next_buf->lvds_using)
		return 0;

	/* Pre-load the next buffer address for the next frame. */
	next_buf->lvds_using = true;
	if (aic_lvds_rx_buf_reload(link, next_buf)) {
		next_buf->lvds_using = false;
		return -EINVAL;
	}
	link->stat.update++;

	return 0;
}

/* ===========================================================================
 * VB2 queue operations
 * =========================================================================== */

static int aic_lvds_rx_queue_setup(struct vb2_queue *vq,
				   unsigned int *nbuffers,
				   unsigned int *nplanes,
				   unsigned int sizes[],
				   struct device *alloc_devs[])
{
	struct aic_lvds_rx_link *link = vb2_get_drv_priv(vq);
	unsigned int room;

	if (!link->fmt.plane_fmt[0].sizeimage)
		return -EINVAL;

	/*
	 * vbuf[] has LVDS_RX_MAX_BUF slots indexed by the vb2 buffer index.
	 * Cap from vq->num_buffers, not *nbuffers: CREATE_BUFS passes the
	 * additional count.
	 */
	room = vq->num_buffers >= LVDS_RX_MAX_BUF ? 0 :
	       LVDS_RX_MAX_BUF - vq->num_buffers;
	if (*nbuffers > room) {
		if (!room)
			return -ENOSPC;
		*nbuffers = room;
	}

	if (*nplanes) {
		if (*nplanes != 1)
			return -EINVAL;
		if (sizes[0] < link->fmt.plane_fmt[0].sizeimage)
			return -EINVAL;
		return 0;
	}

	*nplanes = 1;
	sizes[0] = link->fmt.plane_fmt[0].sizeimage;
	return 0;
}

static int aic_lvds_rx_buf_prepare(struct vb2_buffer *vb)
{
	struct aic_lvds_rx_link *link = vb2_get_drv_priv(vb->vb2_queue);
	struct aic_lvds_rx_buf *buf = vb2_to_lvds_rx_buf(vb);
	unsigned long size = link->fmt.plane_fmt[0].sizeimage;

	if (vb2_plane_size(vb, 0) < size) {
		dev_err(link->lvds->dev, "buffer too small (%lu < %lu)\n",
			vb2_plane_size(vb, 0), size);
		return -EINVAL;
	}

	vb2_set_plane_payload(vb, 0, size);
	buf->paddr = vb2_dma_contig_plane_dma_addr(vb, 0);
	return 0;
}

static void aic_lvds_rx_buf_queue(struct vb2_buffer *vb)
{
	struct aic_lvds_rx_link *link = vb2_get_drv_priv(vb->vb2_queue);
	struct aic_lvds_rx_buf *buf = vb2_to_lvds_rx_buf(vb);
	unsigned long flags;

	dev_dbg(link->lvds->dev, "Q buf %d\n", buf->vb.vb2_buf.index);

	spin_lock_irqsave(&link->qlock, flags);
	buf->lvds_using = false;
	list_add_tail(&buf->list, &link->buf_list);
	spin_unlock_irqrestore(&link->qlock, flags);
}

static void aic_lvds_rx_return_all_buffers(struct aic_lvds_rx_link *link,
					   enum vb2_buffer_state state)
{
	int i;
	struct aic_lvds_rx_buf *buf, *node;

	list_for_each_entry_safe(buf, node, &link->buf_list, list) {
		vb2_buffer_done(&buf->vb.vb2_buf, state);
		buf->lvds_using = false;
		list_del(&buf->list);
	}

	for (i = 0; i < LVDS_RX_MAX_BUF; i++) {
		if (!link->vbuf[i])
			continue;
		link->vbuf[i] = NULL;
	}
}

static int aic_lvds_rx_start_streaming(struct vb2_queue *vq,
				       unsigned int count)
{
	struct aic_lvds_rx_link *link = vb2_get_drv_priv(vq);
	struct aic_lvds_rx *lvds = link->lvds;
	u32 ch = lvds_rx_index(link);
	struct aic_lvds_rx_buf *buf;
	unsigned long flags, hwflags;
	int ret = 0;

	dev_dbg(lvds->dev, "CH%d start stream, count %d\n", ch, count);

	ret = video_device_pipeline_start(&link->vdev, &link->vdev.pipe);
	if (ret < 0)
		goto err_clear_dma_queue;

	/* If resume failed, the controller is off; enabling a link would write
	 * to unpowered registers.  power_state is protected by power_lock;
	 * start_streaming() runs in process context.
	 */
	mutex_lock(&lvds->power_lock);
	if (lvds->power_state != LVDS_RX_POWER_ON) {
		mutex_unlock(&lvds->power_lock);
		ret = -EBUSY;
		goto err_disable_pipeline;
	}
	mutex_unlock(&lvds->power_lock);

	spin_lock_irqsave(&link->qlock, flags);
	if (link->state != LVDS_RX_LINK_IDLE) {
		spin_unlock_irqrestore(&link->qlock, flags);
		ret = -EBUSY;
		goto err_disable_pipeline;
	}
	spin_unlock_irqrestore(&link->qlock, flags);

	/* The global control register holds the RX enable bits and the RGB
	 * order of every link, so it must never be written from one channel's
	 * state alone.
	 */
	spin_lock_irqsave(&lvds->hw_lock, flags);
	aic_lvds_rx_set_cfg(lvds);
	spin_unlock_irqrestore(&lvds->hw_lock, flags);

	spin_lock_irqsave(&link->qlock, flags);

	/* Reset the counters under the lock that the ISR takes for them. */
	link->sequence = 0;
	memset(&link->stat, 0, sizeof(link->stat));
	link->stat.timestamp = jiffies;

	ret = aic_lvds_rx_set_size(lvds, ch);
	if (ret) {
		spin_unlock_irqrestore(&link->qlock, flags);
		goto err_disable_pipeline;
	}
	aic_lvds_rx_set_pol(lvds, ch);
	aic_lvds_rx_record_mode(lvds, ch);

	/* Prepare the first buffer in hardware.  vb2 guarantees the minimum
	 * number of buffers, but check the list anyway.
	 */
	if (list_empty(&link->buf_list)) {
		spin_unlock_irqrestore(&link->qlock, flags);
		ret = -EINVAL;
		goto err_disable_pipeline;
	}

	buf = list_first_entry(&link->buf_list, struct aic_lvds_rx_buf, list);
	buf->lvds_using = true;
	ret = aic_lvds_rx_buf_reload(link, buf);
	if (ret) {
		spin_unlock_irqrestore(&link->qlock, flags);
		goto err_disable_pipeline;
	}

	aic_lvds_rx_clr_int(lvds, ch);
	aic_lvds_rx_enable_int(lvds, ch, 1);

	spin_lock_irqsave(&lvds->hw_lock, hwflags);
	aic_lvds_rx_input_enable(lvds, ch, 1);
	spin_unlock_irqrestore(&lvds->hw_lock, hwflags);

	aic_lvds_rx_capture_start(lvds, ch);
	aic_lvds_rx_update_ctl(lvds, ch);

	/* The whole hardware sequence is under qlock, so the ISR cannot see
	 * this state until the stream is fully armed.
	 */
	link->state = LVDS_RX_LINK_STREAMING;

	spin_unlock_irqrestore(&link->qlock, flags);
	return 0;

err_disable_pipeline:
	video_device_pipeline_stop(&link->vdev);

err_clear_dma_queue:
	spin_lock_irqsave(&link->qlock, flags);
	aic_lvds_rx_return_all_buffers(link, VB2_BUF_STATE_QUEUED);
	spin_unlock_irqrestore(&link->qlock, flags);
	return ret;
}

/*
 * Wait until the writeback engine of a link is quiescent.  CURRENT_FRAME is
 * the primary, frame-level evidence; READ_ADDR covers a half-written frame
 * whose frame counter has not advanced yet.
 *
 * The snapshots are taken under link->qlock; the sleep happens outside it.
 * The caller must not hold link->qlock or hw_lock.
 */
static int aic_lvds_rx_wait_engine_stable(struct aic_lvds_rx_link *link)
{
	struct aic_lvds_rx *lvds = link->lvds;
	u32 ch = lvds_rx_index(link);
	const s64 stable_us = LVDS_RX_STOP_STABLE_MS * USEC_PER_MSEC;
	const s64 warn_us = LVDS_RX_STOP_WARN_MS * USEC_PER_MSEC;
	const s64 timeout_us = LVDS_RX_STOP_TIMEOUT_MS * USEC_PER_MSEC;
	unsigned long flags;
	u32 last_rd, last_cf, rd, cf;
	bool warned = false;
	ktime_t start, last_change;

	spin_lock_irqsave(&link->qlock, flags);
	last_rd = aic_lvds_rx_read_addr(lvds, ch);
	last_cf = aic_lvds_rx_current_frame(lvds, ch);
	spin_unlock_irqrestore(&link->qlock, flags);

	start = ktime_get();
	last_change = start;

	for (;;) {
		s64 elapsed;

		usleep_range(2000, 3000);

		spin_lock_irqsave(&link->qlock, flags);
		rd = aic_lvds_rx_read_addr(lvds, ch);
		cf = aic_lvds_rx_current_frame(lvds, ch);
		spin_unlock_irqrestore(&link->qlock, flags);

		if (rd != last_rd || cf != last_cf) {
			last_rd = rd;
			last_cf = cf;
			last_change = ktime_get();
		}

		if (ktime_us_delta(ktime_get(), last_change) >= stable_us)
			return 0;

		elapsed = ktime_us_delta(ktime_get(), start);
		if (!warned && elapsed >= warn_us) {
			dev_warn(lvds->dev, "CH%u stop taking > %u ms\n",
				 ch, LVDS_RX_STOP_WARN_MS);
			warned = true;
		}
		if (elapsed >= timeout_us)
			return -ETIMEDOUT;
	}
}

static void aic_lvds_rx_stop_streaming(struct vb2_queue *vq)
{
	struct aic_lvds_rx_link *link = vb2_get_drv_priv(vq);
	struct aic_lvds_rx *lvds = link->lvds;
	u32 ch = lvds_rx_index(link);
	unsigned long flags, hwflags;
	int ret;

	LVDS_RX_INFO("[LVDS RX] Stop stream\n");

	/*
	 * Stop the hardware under qlock: the ISR cannot deliver anything until
	 * the unlock, and the state leaves STREAMING just before it.
	 */
	spin_lock_irqsave(&link->qlock, flags);
	if (link->state != LVDS_RX_LINK_STREAMING) {
		aic_lvds_rx_return_all_buffers(link, VB2_BUF_STATE_ERROR);
		spin_unlock_irqrestore(&link->qlock, flags);
		return;
	}
	aic_lvds_rx_enable_int(lvds, ch, 0);

	spin_lock_irqsave(&lvds->hw_lock, hwflags);
	aic_lvds_rx_input_enable(lvds, ch, 0);
	spin_unlock_irqrestore(&lvds->hw_lock, hwflags);

	aic_lvds_rx_capture_stop(lvds, ch);
	aic_lvds_rx_update_ctl(lvds, ch);

	/* Clear status latched just before the interrupt was disabled. */
	aic_lvds_rx_clr_int(lvds, ch);

	/* The hardware is fully stopped; keep the ISR from delivering frames
	 * while the engine drains.  It cannot run before the unlock.
	 */
	link->state = LVDS_RX_LINK_STOPPING;
	spin_unlock_irqrestore(&link->qlock, flags);

	/*
	 * The engine may still be draining.  Only hand the buffers back once
	 * READ_ADDR and CURRENT_FRAME have been quiet, or userspace may reuse
	 * them while the writeback is still running.
	 */
	ret = aic_lvds_rx_wait_engine_stable(link);

	spin_lock_irqsave(&link->qlock, flags);
	if (ret) {
		dev_err(lvds->dev, "CH%u stop not confirmed\n", ch);
		link->stat.drain_timeouts++;
	}

	aic_lvds_rx_return_all_buffers(link, VB2_BUF_STATE_ERROR);
	spin_unlock_irqrestore(&link->qlock, flags);

	video_device_pipeline_stop(&link->vdev);

	/* Advertise IDLE only after the drain, the buffer hand-back and the
	 * pipeline teardown are complete.  Until here STOPPING keeps suspend
	 * from powering the controller down.
	 */
	spin_lock_irqsave(&link->qlock, flags);
	link->state = LVDS_RX_LINK_IDLE;
	spin_unlock_irqrestore(&link->qlock, flags);
}

static const struct vb2_ops aic_lvds_rx_qops = {
	.queue_setup		= aic_lvds_rx_queue_setup,
	.buf_prepare		= aic_lvds_rx_buf_prepare,
	.buf_queue		= aic_lvds_rx_buf_queue,
	.start_streaming	= aic_lvds_rx_start_streaming,
	.stop_streaming		= aic_lvds_rx_stop_streaming,
	.wait_prepare		= vb2_ops_wait_prepare,
	.wait_finish		= vb2_ops_wait_finish,
};

/* ===========================================================================
 * Interrupt service routine
 * =========================================================================== */

/* Called with link->qlock held */
static int aic_lvds_rx_link_isr(struct aic_lvds_rx_link *link, u32 sta)
{
	struct aic_lvds_rx *lvds = link->lvds;
	unsigned long flags;
	u32 err = 0;

	dev_dbg(lvds->dev, "CH%d IRQ status %#x, sequence %d\n",
		lvds_rx_index(link), sta, link->sequence);

	if (sta & LVDS_RX_IRQ_BUF_FULL) {
		link->stat.full++;
		LVDS_RX_INFO("[LVDS RX] Buf is full! %#x\n", sta);
		err = 1;
	}

	if (sta & LVDS_RX_IRQ_IN_VER_CHG) {
		link->stat.ver_chg++;
		LVDS_RX_INFO("[LVDS RX] Line number changed %#x\n", sta);
	}

	if (sta & LVDS_RX_IRQ_IN_HOR_CHG) {
		link->stat.hor_chg++;
		LVDS_RX_INFO("[LVDS RX] Line length changed %#x\n", sta);
	}

	/*
	 * Keep FRA_DONE before HNUM.  A successor counts as preloaded only if
	 * an earlier ISR set it at HNUM; when both bits are latched together,
	 * handling HNUM first would create that evidence in this invocation
	 * and could deliver a buffer still being written.
	 */
	if (sta & LVDS_RX_IRQ_FRA_DONE) {
		link->stat.sequence++;
		if (err) {
			/* LVDS_RX_CTL is also written from process context */
			spin_lock_irqsave(&lvds->hw_lock, flags);
			aic_lvds_rx_clr_fifo(lvds);
			spin_unlock_irqrestore(&lvds->hw_lock, flags);
		}

		if (aic_lvds_rx_frame_done(link, err))
			dev_warn(lvds->dev, "Failed to complete buf of CH%d\n",
				 lvds_rx_index(link));
	}

	if (sta & LVDS_RX_IRQ_HNUM) {
		if (aic_lvds_rx_update_addr(link))
			LVDS_RX_INFO("[LVDS RX] Failed to update buf. sta %#x\n",
				     sta);
	}

	aic_lvds_rx_show_stat(link);

	return 0;
}

irqreturn_t aic_lvds_rx_isr(int irq, void *data)
{
	struct aic_lvds_rx *lvds = data;
	u32 pending = readl(lvds->regs + LVDS_RX_CHL_IRQ_STA);
	u32 ch;

	for (ch = 0; ch < LVDS_RX_MAX_CH; ch++) {
		struct aic_lvds_rx_link *link = &lvds->link[ch];
		unsigned long flags;
		u32 sta;

		if (!(pending & BIT(ch)))
			continue;

		/* Clear the status under qlock, so it cannot race the
		 * clr_int() in stop_streaming() and re-latch a bit cleared
		 * there.  It is cleared even when the channel is not ours to
		 * service, because the interrupt line is shared.
		 */
		spin_lock_irqsave(&link->qlock, flags);
		sta = aic_lvds_rx_clr_int(lvds, ch);
		if (sta && lvds_rx_owns_video(lvds, ch))
			aic_lvds_rx_link_isr(link, sta);
		spin_unlock_irqrestore(&link->qlock, flags);
	}

	return IRQ_HANDLED;
}

int aic_lvds_rx_buf_register(struct aic_lvds_rx *lvds, u32 video_idx, u32 ch)
{
	struct aic_lvds_rx_link *link = &lvds->link[ch];
	struct vb2_queue *q = &link->queue;
	int ret = 0, i;

	INIT_LIST_HEAD(&link->buf_list);
	for (i = 0; i < LVDS_RX_MAX_BUF; i++)
		link->vbuf[i] = NULL;

	q->min_buffers_needed = LVDS_RX_MIN_BUF;
	q->type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
	q->io_modes = VB2_MMAP;
	q->lock = &link->lock;
	q->drv_priv = link;
	q->buf_struct_size = sizeof(struct aic_lvds_rx_buf);
	q->ops = &aic_lvds_rx_qops;
	q->mem_ops = &vb2_dma_contig_memops;
	q->timestamp_flags = V4L2_BUF_FLAG_TIMESTAMP_MONOTONIC;
	q->dev = lvds->dev;

	ret = vb2_queue_init(q);
	if (ret < 0) {
		dev_err(lvds->dev,
			"video%u (ch%u): failed to initialize VB2 queue: %d\n",
			video_idx, ch, ret);
		return ret;
	}

	return 0;
}

void aic_lvds_rx_buf_unregister(struct aic_lvds_rx *lvds, u32 ch)
{
	vb2_queue_release(&lvds->link[ch].queue);
}
