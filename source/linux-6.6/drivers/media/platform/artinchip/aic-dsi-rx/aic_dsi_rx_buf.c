// SPDX-License-Identifier: GPL-2.0-only
/*
 * The buffer management of ArtInChip DSI Rx controller driver.
 *
 * Copyright (C) 2020-2025 ArtInChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#include <linux/device.h>
#include <linux/interrupt.h>
#include <linux/list.h>
#include <linux/mutex.h>
#include <linux/spinlock.h>
#include <media/videobuf2-dma-contig.h>
#include <media/videobuf2-v4l2.h>
#include <media/v4l2-ctrls.h>

#include "aic_dsi_rx.h"

static u32 debug;
module_param(debug, uint, 0644);
MODULE_PARM_DESC(debug, "Debug level of DSI Rx driver: bit0=buf logs, bit1=stat spam");

#define DSI_DEBUG_BUF		BIT(0)
#define DSI_DEBUG_STAT		BIT(1)
#define DSI_INFO(fmt, args...) \
	do { \
		if (debug & DSI_DEBUG_BUF) \
			pr_info(fmt, ##args); \
	} while (0)

#define BUF_IS_INVALID(index)	(((index) < 0) || ((index) >= DSI_MAX_BUF))

static inline struct aic_dsi_buf *vb2_v4l2_to_dsi_buffer(const struct vb2_v4l2_buffer *p)
{
	return container_of(p, struct aic_dsi_buf, vb);
}

static inline struct aic_dsi_buf *vb2_to_dsi_buffer(const struct vb2_buffer *p)
{
	return vb2_v4l2_to_dsi_buffer(to_vb2_v4l2_buffer(p));
}


#define CNT_TO_FPS(cur, prev, ms)	(((cur) - (prev)) * 10000 / (ms))
static void aic_dsi_show_stat(struct aic_dsi_vdev *dsi_vdev)
{
	struct aic_dsi_stat *cur = &dsi_vdev->stat;
	u32 thd = 1000, *err_ptr = &cur->drop;
	static unsigned long start_tick;
	static u64 prev_err_sum;
	u64 err_sum = 0;

	if (!READ_ONCE(dsi_vdev->streaming))
		return;

	if (debug & DSI_DEBUG_STAT)
		thd /= 10;

	if (!start_tick)
		start_tick = jiffies;

	for (int i = 0; i <= ((long)&cur->wb_timeout - (long)&cur->drop) / 4; i++, err_ptr++)
		err_sum += *err_ptr;

	if (!err_sum || prev_err_sum == err_sum)
		return;

	if (err_sum % thd && time_is_after_jiffies(cur->timestamp + HZ * thd))
		return;

	pr_warn("[DSI Rx][%ld s]: Dn %d, Up %d/%d, Dp %d, Nob %d, Rx trg %d,\n"
		"  Err rpt %d, FIFO fatal %d, WB timeout %d,\n"
		"  VDI %d-%d, CDI %d-%d, DSI dev %d-%d, PHY %d-%d\n"
		"  ISR %d main[%d/%d/%d/%d/%d/%d]\n",
		(jiffies - start_tick) / HZ,
		cur->done, cur->sequence, cur->update, cur->drop, cur->no_buf,
		cur->rx_trigger, cur->err_report, cur->fifo_fatal, cur->wb_timeout,
		cur->vdi, cur->vdi_fatal, cur->cdi, cur->cdi_fatal,
		cur->dsi_dev, cur->dsi_dev_fatal, cur->phy, cur->phy_fatal,
		cur->irq_total,
		cur->irq_main[0], cur->irq_main[1], cur->irq_main[2],
		cur->irq_main[3], cur->irq_main[4], cur->irq_main[5]);
	cur->timestamp = jiffies;
	prev_err_sum = err_sum;
}

static int aic_dsi_queue_setup(struct vb2_queue *vq,
			       unsigned int *nbuffers,
			       unsigned int *nplanes,
			       unsigned int sizes[],
			       struct device *alloc_devs[])
{
	struct aic_dsi_vdev *dsi_vdev = vb2_get_drv_priv(vq);
	struct aic_dsi *dsi = dsi_vdev->dsi;
	unsigned int num_planes = dsi->fmt.num_planes;
	unsigned int i;

	if (*nplanes) {
		if (*nplanes != num_planes)
			return -EINVAL;

		for (i = 0; i < num_planes; i++)
			if (sizes[i] < dsi->fmt.plane_fmt[i].sizeimage)
				return -EINVAL;
		return 0;
	}

	if (*nbuffers > DSI_MAX_BUF)
		*nbuffers = DSI_MAX_BUF;

	*nplanes = num_planes;
	for (i = 0; i < num_planes; i++)
		sizes[i] = dsi->fmt.plane_fmt[i].sizeimage;

	return 0;
};

static int aic_dsi_buf_prepare(struct vb2_buffer *vb)
{
	struct aic_dsi_vdev *dsi_vdev = vb2_get_drv_priv(vb->vb2_queue);
	struct aic_dsi *dsi = dsi_vdev->dsi;
	struct aic_dsi_buf *buf = vb2_to_dsi_buffer(vb);
	unsigned int i;

	for (i = 0; i < dsi->fmt.num_planes; i++) {
		unsigned long size = dsi->fmt.plane_fmt[i].sizeimage;

		if (vb2_plane_size(vb, i) < size) {
			dev_err(dsi->dev, "buffer too small (%lu < %lu)\n",
				vb2_plane_size(vb, i), size);
			return -EINVAL;
		}

		vb2_set_plane_payload(vb, i, size);
		buf->paddr[i] = vb2_dma_contig_plane_dma_addr(vb, i);
	}

	return 0;
}

static int aic_dsi_buf_reload(struct aic_dsi *dsi, struct aic_dsi_buf *buf, char *who)
{
	struct aic_dsi_vdev *dsi_vdev = dsi->dsi_vdev;
	struct vb2_v4l2_buffer *vb = &buf->vb;
	int index = vb->vb2_buf.index;

	dev_dbg(&dsi_vdev->vdev.dev, "%s: Set the buf %d to register", who, index);
	/*
	 * We should never end up in a situation where we overwrite an
	 * already filled slot.
	 */
	if (WARN_ON(dsi_vdev->vbuf[index]))
		return -EINVAL;

	dsi_vdev->vbuf[index] = vb;

	aic_dsi_update_buf_addr(dsi, buf);
	aic_dsi_update_ctl(dsi);
	return 0;
}

static void aic_dsi_buf_mark_done(struct aic_dsi *dsi,
				  struct vb2_v4l2_buffer *vb,
				  unsigned int sequence, u32 err)
{
	struct aic_dsi_vdev *dsi_vdev = dsi->dsi_vdev;
	struct device *dev = &dsi_vdev->vdev.dev;
	int index = vb->vb2_buf.index;

	dev_dbg(dev, "Mark the buf %d done\n\n", index);
	if (!dsi_vdev->vbuf[index]) {
		dev_dbg(dev, "Buffer %d was empty!\n", index);
		return;
	}

	vb = dsi_vdev->vbuf[index];
	vb->field = dsi->fmt.field;
	vb->sequence = sequence;
	vb->vb2_buf.timestamp = ktime_get_ns();
	if (err)
		vb2_buffer_done(&vb->vb2_buf, VB2_BUF_STATE_ERROR);
	else
		vb2_buffer_done(&vb->vb2_buf, VB2_BUF_STATE_DONE);

	dsi_vdev->vbuf[index] = NULL;
}

static int aic_dsi_frame_done(struct aic_dsi *dsi, u32 err)
{
	struct aic_dsi_vdev *dsi_vdev = dsi->dsi_vdev;
	struct aic_dsi_stat *stat = &dsi_vdev->stat;
	struct device *dev = &dsi_vdev->vdev.dev;
	struct aic_dsi_buf *cur_buf;
	struct aic_dsi_buf *next_buf;
	static bool need_skip;

	if (need_skip) {
		need_skip = false;
		return 0;
	}
	if (list_empty(&dsi_vdev->buf_list)) {
		DSI_INFO("[DSI Rx] Done: No buf available!\n");
		stat->no_buf++;
		aic_dsi_show_stat(dsi_vdev);
		return 0;
	}

	cur_buf = list_first_entry(&dsi_vdev->buf_list, struct aic_dsi_buf, list);
	dev_dbg(dev, "Done: cur: index %d, hw_using %d\n",
		cur_buf->vb.vb2_buf.index, cur_buf->hw_using);
	if (BUF_IS_INVALID(cur_buf->vb.vb2_buf.index)) {
		dev_err(dev, "Invalid buf %d\n", cur_buf->vb.vb2_buf.index);
		return -1;
	}

	/* If cur_buf is a new one queued, DSI should use it first */
	if (!cur_buf->hw_using) {
		dev_dbg(dev, "Buf %d is free just now\n",
			cur_buf->vb.vb2_buf.index);
		cur_buf->hw_using = true;
		aic_dsi_buf_reload(dsi, cur_buf, "Done");
		stat->sequence++;
		need_skip = true;
		return 0;
	}

	/* If cur_buf is the last one in the list, keep it for HW to write.
	 * Delivering would leave HW pointing at freed memory.
	 */
	if (cur_buf == list_last_entry(&dsi_vdev->buf_list, struct aic_dsi_buf, list)) {
		dev_warn(dev, "Done: It's the last buf %d, keep in buf list\n",
			 cur_buf->vb.vb2_buf.index);
		return 0;
	}

	/* The next buf must already be preloaded (claimed by update_addr at
	 * this frame's LINEMEET) so HW switches away from cur_buf at the frame
	 * boundary. If it is not yet (e.g. it was just re-queued after this
	 * frame's LINEMEET), hold the delivery: the next LINEMEET will preload
	 * it and the following FINISH_DONE can then safely deliver cur_buf.
	 * Delivering now would leave HW writing into freed memory.
	 */
	next_buf = list_next_entry(cur_buf, list);
	if (!next_buf->hw_using) {
		dev_dbg(dev, "Done: next buf%d not preloaded, hold buf%d\n",
			next_buf->vb.vb2_buf.index, cur_buf->vb.vb2_buf.index);
		return 0;
	}

	/* Report the current buffer as done */
	list_del(&cur_buf->list);
	aic_dsi_buf_mark_done(dsi, &cur_buf->vb, stat->sequence, err);

	return 0;
}

static int aic_dsi_update_addr(struct aic_dsi *dsi)
{
	struct aic_dsi_vdev *dsi_vdev = dsi->dsi_vdev;
	struct aic_dsi_stat *stat = &dsi_vdev->stat;
	struct device *dev = &dsi_vdev->vdev.dev;
	struct aic_dsi_buf *cur_buf;
	struct aic_dsi_buf *next_buf;

	if (!READ_ONCE(dsi_vdev->streaming))
		return 0;

	if (list_empty(&dsi_vdev->buf_list)) {
		DSI_INFO("[DSI Rx] Update: No buf available!\n");
		stat->no_buf++;
		aic_dsi_show_stat(dsi_vdev);
		return -1;
	}

	cur_buf = list_first_entry(&dsi_vdev->buf_list, struct aic_dsi_buf, list);
	dev_dbg(dev, "Update: cur: index %d, hw_using %d\n",
		cur_buf->vb.vb2_buf.index, cur_buf->hw_using);
	if (BUF_IS_INVALID(cur_buf->vb.vb2_buf.index)) {
		dev_err(dev, "Update: Cur buf %d is invalid\n",
			cur_buf->vb.vb2_buf.index);
		return -1;
	}

	if (!cur_buf->hw_using) {
		dev_warn(dev, "Cur buf%d is not active!\n", cur_buf->vb.vb2_buf.index);
		return -1;
	}

	if (cur_buf == list_last_entry(&dsi_vdev->buf_list, struct aic_dsi_buf,
				       list)) {
		DSI_INFO("Update: It's the last buf!\n");
		return 0;
	}
	next_buf = list_next_entry(cur_buf, list);
	if (!next_buf || BUF_IS_INVALID(next_buf->vb.vb2_buf.index)) {
		dev_err(dev, "Update: Next buf is invalid\n");
		return -1;
	}
	dev_dbg(dev, "Update: Next: index %d, hw_using %d\n",
		next_buf->vb.vb2_buf.index, next_buf->hw_using);

	/* HW can use the next buf as output. */
	if (!next_buf->hw_using) {
		next_buf->hw_using = true;
		aic_dsi_buf_reload(dsi, next_buf, "Update");
		stat->sequence++;
	} else {
		if (stat->sequence == 1)
			return 0;

		stat->drop++;
		aic_dsi_show_stat(dsi_vdev);
		/* This should not happened! */
		DSI_INFO("[DSI Rx] HW is using two buf %d & %d\n",
			 cur_buf->vb.vb2_buf.index, next_buf->vb.vb2_buf.index);
		return -1;
	}

	return 0;
}

static void aic_dsi_buf_queue(struct vb2_buffer *vb)
{
	struct aic_dsi_vdev *dsi_vdev = vb2_get_drv_priv(vb->vb2_queue);
	struct aic_dsi_buf *buf = vb2_to_dsi_buffer(vb);
	unsigned long flags;

	dev_dbg(&dsi_vdev->vdev.dev, "Q buf %d\n", buf->vb.vb2_buf.index);

	spin_lock_irqsave(&dsi_vdev->qlock, flags);
	buf->hw_using = false;
	list_add_tail(&buf->list, &dsi_vdev->buf_list);
	spin_unlock_irqrestore(&dsi_vdev->qlock, flags);
}

static void aic_dsi_return_all_buffers(struct aic_dsi_vdev *dsi_vdev,
				       enum vb2_buffer_state state)
{
	struct aic_dsi_buf *buf, *node;
	int i;

	list_for_each_entry_safe(buf, node, &dsi_vdev->buf_list, list) {
		vb2_buffer_done(&buf->vb.vb2_buf, state);
		buf->hw_using = false;
		list_del(&buf->list);
	}

	for (i = 0; i < DSI_MAX_BUF; i++) {
		if (!dsi_vdev->vbuf[i])
			continue;

		dsi_vdev->vbuf[i] = NULL;
	}
}

static int aic_dsi_dphy_setup(struct aic_dsi *dsi)
{
	struct phy_configure_opts_mipi_dphy *dphy_cfg = &dsi->dphy_opts.mipi_dphy;
	unsigned long pixel_rate = 0;
	u32 bpp = 0;
	int ret;

	/* The DSI input comes from an external source, the pixel rate is
	 * described by our own DT node instead of a source subdev control.
	 */
	pixel_rate = dsi->cfg.pixclk;
	if (!pixel_rate) {
		dev_err(dsi->dev, "DSI pixel rate is zero!\n");
		return -1;
	}

	/* Select MIPI_DSI_RX as the owner of D-PHY1 in SYSCFG */
	if (dsi->syscfg) {
		ret = regmap_update_bits(dsi->syscfg, SYSCFG_MIPI_DPHY_CFG,
					 MIPI_DPHY1_SEL, MIPI_DPHY1_SEL);
		if (ret) {
			dev_err(dsi->dev, "Failed to select D-PHY for DSI Rx\n");
			return -1;
		}
	}

	if (phy_init(dsi->dphy)) {
		dev_err(dsi->dev, "Failed to init dphy %s\n", dev_name(&dsi->dphy->dev));
		return -1;
	}

	bpp = aic_dsi_fmt_to_bpp(dsi->cfg.input_fmt);
	phy_mipi_dphy_get_default_config(pixel_rate, bpp, dsi->cfg.data_lanes, dphy_cfg);
	dev_info(dsi->dev, "DPHY config: pixclk %ld MHz, BPP %d, %d lanes, HS clk %lu MHz\n",
		 pixel_rate / MHZ, bpp, dsi->cfg.data_lanes,
		 dphy_cfg->hs_clk_rate / MHZ);

	aic_dsi_dphy_poweron(dsi);
	aic_dsi_dphy_reset(dsi);

	if (phy_configure(dsi->dphy, &dsi->dphy_opts)) {
		dev_err(dsi->dev, "Failed to configure MIPI DPHY\n");
		/* phy_init() above succeeded, undo it before bailing out */
		phy_exit(dsi->dphy);
		return -1;
	}

	aic_dsi_reset(dsi);
	return 0;
}

static int aic_dsi_start_streaming(struct vb2_queue *vq, unsigned int count)
{
	struct aic_dsi_vdev *dsi_vdev = vb2_get_drv_priv(vq);
	struct aic_dsi *dsi = dsi_vdev->dsi;
	struct aic_dsi_buf *buf;
	unsigned long flags;
	int ret = 0;

	dev_dbg(&dsi_vdev->vdev.dev, "Starting capture\n");

	dsi_vdev->stat.timestamp = jiffies;
	dsi_vdev->stat.sequence = 0;
	ret = aic_dsi_dphy_setup(dsi);
	if (ret < 0)
		goto err_clear_dma_queue;

	ret = video_device_pipeline_start(&dsi_vdev->vdev, &dsi_vdev->vdev.pipe);
	if (ret < 0)
		goto err_dphy_exit;

	spin_lock_irqsave(&dsi_vdev->qlock, flags);

	aic_dsi_set_cfg(dsi);

	aic_dsi_clr_irq_main(dsi);

	/* Prepare our buffers in hardware */
	buf = list_first_entry(&dsi_vdev->buf_list, struct aic_dsi_buf, list);
	buf->hw_using = true;
	ret = aic_dsi_buf_reload(dsi, buf, "Start");
	if (ret) {
		spin_unlock_irqrestore(&dsi_vdev->qlock, flags);
		goto err_disable_pipeline;
	}

	aic_dsi_capture_start(dsi);
	aic_dsi_update_ctl(dsi);

	spin_unlock_irqrestore(&dsi_vdev->qlock, flags);

	WRITE_ONCE(dsi_vdev->streaming, true);
	aic_dsi_enable_irq(dsi, true);
#ifdef DSI_USE_CDI
	aic_dsi_cdi_enable(dsi, true);
#endif
	aic_dsi_wb_enable(dsi, true);

	return 0;

err_disable_pipeline:
	video_device_pipeline_stop(&dsi_vdev->vdev);

err_dphy_exit:
	/* dphy_setup() succeeded here, so its phy_init() must be balanced */
	phy_exit(dsi->dphy);

err_clear_dma_queue:
	spin_lock_irqsave(&dsi_vdev->qlock, flags);
	aic_dsi_return_all_buffers(dsi_vdev, VB2_BUF_STATE_QUEUED);
	spin_unlock_irqrestore(&dsi_vdev->qlock, flags);

	return ret;
}

void aic_dsi_wait_streaming(struct aic_dsi_vdev *dsi_vdev)
{
	struct device *dev = &dsi_vdev->vdev.dev;

	if (!READ_ONCE(dsi_vdev->streaming))
		return;

	WRITE_ONCE(dsi_vdev->streaming, false);
	DSI_INFO("[DSI Rx] Wait streaming done\n");
	if (wait_for_completion_timeout(&dsi_vdev->finished, msecs_to_jiffies(200)) == 0)
		dev_warn(dev, "Wait for stop streaming timeout!\n");
}

static void aic_dsi_stop_streaming(struct vb2_queue *vq)
{
	struct aic_dsi_vdev *dsi_vdev = vb2_get_drv_priv(vq);
	struct aic_dsi *dsi = dsi_vdev->dsi;
	unsigned long flags;

	dev_dbg(&dsi_vdev->vdev.dev, "Stopping capture\n");
	aic_dsi_wait_streaming(dsi_vdev);

	aic_dsi_enable_irq(dsi, false);
	aic_dsi_capture_stop(dsi);
#ifdef DSI_USE_CDI
	aic_dsi_cdi_enable(dsi, false);
#endif
	aic_dsi_wb_enable(dsi, false);
	aic_dsi_update_ctl(dsi);

	/* Release all active buffers */
	spin_lock_irqsave(&dsi_vdev->qlock, flags);
	aic_dsi_return_all_buffers(dsi_vdev, VB2_BUF_STATE_ERROR);
	spin_unlock_irqrestore(&dsi_vdev->qlock, flags);

	video_device_pipeline_stop(&dsi_vdev->vdev);

	/* Balance the phy_init() done in aic_dsi_dphy_setup() */
	phy_exit(dsi->dphy);
}

static const struct vb2_ops aic_dsi_qops = {
	.queue_setup		= aic_dsi_queue_setup,
	.buf_prepare		= aic_dsi_buf_prepare,
	.buf_queue		= aic_dsi_buf_queue,
	.start_streaming	= aic_dsi_start_streaming,
	.stop_streaming		= aic_dsi_stop_streaming,
	.wait_prepare		= vb2_ops_wait_prepare,
	.wait_finish		= vb2_ops_wait_finish,
};

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-value"
static int aic_dsi_check_com_irq(struct aic_dsi *dsi, u32 main, u32 sta,
				 struct aic_dsi_irq_bit *irq_bits, char *name,
				 u32 *err_cnt)
{
	s32 i, ret = 0;

	DSI_INFO("[DSI Rx] %s error: %#x - %#x\n", name, main, sta);
	for (i = 0; ; i++) {
		if (irq_bits[i].mask == 0)
			break;

		if (sta & irq_bits[i].mask) {
			DSI_INFO("[DSI Rx] %s: %s\n", name, irq_bits[i].desc);
			(*err_cnt)++;
			ret = -1;
		}
	}

	return ret;
}
#pragma GCC diagnostic pop

static int aic_dsi_check_cdi_irq(struct aic_dsi *dsi, int sta)
{
	struct aic_dsi_vdev *dsi_vdev = dsi->dsi_vdev;

	if (sta & DSI_CDI_LP_IRQ_LPRX_PACKET_VALID)
		aic_dsi_handle_cdi(dsi);

	if (sta & DSI_CDI_LP_IRQ_LPTX_PACKET_RDY)
		WRITE_ONCE(dsi_vdev->cdi_tx_ready, true);
	if (sta & DSI_CDI_LP_IRQ_LPRX_FIFO_FULL ||
	    sta & DSI_CDI_LP_IRQ_LPTX_FIFO_FULL) {
		DSI_INFO("[DSI Rx] CDI FIFO is full! %#x\n", sta);
		dsi_vdev->stat.cdi_fifo++;
		aic_dsi_show_stat(dsi_vdev);
	}

	return 0;
}

static int aic_dsi_check_wb_irq(struct aic_dsi *dsi)
{
	struct aic_dsi_vdev *dsi_vdev = dsi->dsi_vdev;
	struct aic_dsi_stat *stat = &dsi_vdev->stat;
	struct device *dev = &dsi_vdev->vdev.dev;
	u32 sta = aic_dsi_clr_irq_wb(dsi);
	int ret = 0;

	dev_dbg(dev, "IRQ WB status %#x, sequence %d\n", sta, dsi_vdev->stat.sequence);
	if (sta & DSI_WB_IRQ_TIMEOUT) {
		DSI_INFO("[DSI Rx] WB timeout! %#x\n", sta);
		stat->wb_timeout++;
		aic_dsi_show_stat(dsi_vdev);
		ret = -1;
	}
	if (sta & DSI_WB_IRQ_FINISH_DONE) {
		spin_lock(&dsi_vdev->qlock);
		if (aic_dsi_frame_done(dsi, 0))
			dev_warn(dev, "Failed to complete buf\n");
		spin_unlock(&dsi_vdev->qlock);
		stat->done++;
	}
	if (sta & DSI_WB_IRQ_LINEMEET) {
		spin_lock(&dsi_vdev->qlock);
		if (aic_dsi_update_addr(dsi))
			DSI_INFO("[DSI Rx] Failed to update buf\n");
		spin_unlock(&dsi_vdev->qlock);
		stat->update++;
	}
	if (sta & DSI_WB_IRQ_CLOSE_DONE)
		complete(&dsi_vdev->finished);

	return ret;
}

static int aic_dsi_check_sub_irq(struct aic_dsi *dsi, u32 main_sta)
{
	struct aic_dsi_stat *stat = &dsi->dsi_vdev->stat;
	int err = 0, i = 0;
	u32 sub_sta = 0;
	struct {
		u32 mask;
		u32 offset;
		u32 *cnt;
		struct aic_dsi_irq_bit *irq_bits;
		char *name;
	} irq_entry[] = {
		{
			DSI_IRQ_ST_MAIN_RX_TRIGGERS,
			DSI_IRQ_ST_RX_TRIGGERS,
			&stat->rx_trigger,
			g_dsi_rx_triggers_irq_bits,
			"Rx triggers"
		}, {
#ifdef DSI_USE_ERR_RPT_IRQ
			DSI_IRQ_ST_MAIN_ERR_RPT,
			DSI_IRQ_ST_ERR_RPT,
			&stat->err_report,
			g_dsi_err_rpt_irq_bits,
			"ERR report"
		}, {
#endif
			DSI_IRQ_ST_MAIN_VDI,
			DSI_IRQ_ST_VDI,
			&stat->vdi,
			g_dsi_vdi_irq_bits,
			"VDI"
		}, {
			DSI_IRQ_ST_MAIN_CDI,
			DSI_IRQ_ST_CDI,
			&stat->cdi,
			g_dsi_cdi_irq_bits,
			"CDI"
		}, {
#ifdef DSI_USE_DSI_DEV_IRQ
			DSI_IRQ_ST_MAIN_DSI_DEV,
			DSI_IRQ_ST_DSI_DEV,
			&stat->dsi_dev,
			g_dsi_dev_irq_bits,
			"DSI dev"
		}, {
#endif
			DSI_IRQ_ST_MAIN_PHY,
			DSI_IRQ_ST_PHY,
			&stat->phy,
			g_dsi_phy_irq_bits,
			"PHY"
		}, {
			DSI_IRQ_ST_MAIN_FIFO_FATAL,
			DSI_IRQ_ST_FIFO_FATAL,
			&stat->fifo_fatal,
			g_dsi_fifo_fatal_irq_bits,
			"FIFO fatal"
		}, {
			DSI_IRQ_ST_MAIN_VDI_FATAL,
			DSI_IRQ_ST_VDI_FATAL,
			&stat->vdi_fatal,
			g_dsi_vdi_fatal_irq_bits,
			"VDI fatal"
		}, {
			DSI_IRQ_ST_MAIN_CDI_FATAL,
			DSI_IRQ_ST_CDI_FATAL,
			&stat->cdi_fatal,
			g_dsi_cdi_fatal_irq_bits,
			"CDI fatal"
		}, {
#ifdef DSI_USE_DSI_DEV_FATAL_IRQ
			DSI_IRQ_ST_MAIN_DSI_DEV_FATAL,
			DSI_IRQ_ST_DSI_DEV_FATAL,
			&stat->dsi_dev_fatal,
			g_dsi_dev_fatal_irq_bits,
			"DSI dev fatal"
		}, {
#endif
			DSI_IRQ_ST_MAIN_PHY_FATAL,
			DSI_IRQ_ST_PHY_FATAL,
			&stat->phy_fatal,
			g_dsi_phy_fatal_irq_bits,
			"PHY fatal"
		}
	};

	for (i = 0; i < ARRAY_SIZE(irq_entry); i++) {
		if (!(irq_entry[i].mask & main_sta))
			continue;

		sub_sta = readl(dsi->regs + irq_entry[i].offset);
		err += aic_dsi_check_com_irq(dsi, main_sta, sub_sta,
					     irq_entry[i].irq_bits,
					     irq_entry[i].name, irq_entry[i].cnt);
	}
	if (err)
		aic_dsi_show_stat(dsi->dsi_vdev);
	return err;
}

irqreturn_t aic_dsi_isr(int irq, void *data)
{
	struct aic_dsi *dsi = data;
	struct aic_dsi_stat *stat = &dsi->dsi_vdev->stat;
	int err = 0;
	u32 sta = 0;

	stat->irq_total++;

	sta = aic_dsi_clr_irq_cdi(dsi);
	if (sta & DSI_CDI_LP_IRQ_CARED)
		err += aic_dsi_check_cdi_irq(dsi, sta);

	if (aic_dsi_wb_has_irq(dsi))
		err += aic_dsi_check_wb_irq(dsi);

	sta = aic_dsi_clr_irq_main(dsi);
	if (sta) {
		if (sta & DSI_IRQ_ST_MAIN_RX_TRIGGERS)
			stat->irq_main[0]++;
		if (sta & DSI_IRQ_ST_MAIN_ERR_RPT)
			stat->irq_main[1]++;
		if (sta & DSI_IRQ_ST_MAIN_DSI_DEV)
			stat->irq_main[2]++;
		if (sta & DSI_IRQ_ST_MAIN_PHY)
			stat->irq_main[3]++;
		if (sta & (DSI_IRQ_ST_MAIN_PHY_FATAL | DSI_IRQ_ST_MAIN_DSI_DEV_FATAL |
			   DSI_IRQ_ST_MAIN_CDI_FATAL | DSI_IRQ_ST_MAIN_VDI_FATAL |
			   DSI_IRQ_ST_MAIN_FIFO_FATAL))
			stat->irq_main[4]++;
		if (sta & (DSI_IRQ_ST_MAIN_VDI | DSI_IRQ_ST_MAIN_CDI))
			stat->irq_main[5]++;
		err += aic_dsi_check_sub_irq(dsi, sta);
	}

	if (err)
		aic_dsi_clr_fifo(dsi);

	return IRQ_HANDLED;
}

int aic_dsi_buf_register(struct aic_dsi *dsi)
{
	struct aic_dsi_vdev *dsi_vdev = dsi->dsi_vdev;
	struct vb2_queue *q = &dsi_vdev->queue;
	int ret;
	int i;

	spin_lock_init(&dsi_vdev->qlock);
	mutex_init(&dsi_vdev->lock);
	init_completion(&dsi_vdev->finished);

	INIT_LIST_HEAD(&dsi_vdev->buf_list);
	for (i = 0; i < DSI_MAX_BUF; i++)
		dsi_vdev->vbuf[i] = NULL;

	q->min_buffers_needed = DSI_MAX_BUF;
	q->type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
	q->io_modes = VB2_MMAP;
	q->lock = &dsi_vdev->lock;
	q->drv_priv = dsi_vdev;
	q->buf_struct_size = sizeof(struct aic_dsi_buf);
	q->ops = &aic_dsi_qops;
	q->mem_ops = &vb2_dma_contig_memops;
	q->timestamp_flags = V4L2_BUF_FLAG_TIMESTAMP_MONOTONIC;
	q->dev = &dsi_vdev->vdev.dev;

	ret = vb2_queue_init(q);
	if (ret < 0) {
		dev_err(&dsi_vdev->vdev.dev, "failed to initialize VB2 queue\n");
		goto err_free_mutex;
	}

	return 0;

err_free_mutex:
	mutex_destroy(&dsi_vdev->lock);
	return ret;
}

void aic_dsi_buf_unregister(struct aic_dsi *dsi)
{
	struct aic_dsi_vdev *dsi_vdev = dsi->dsi_vdev;

	vb2_queue_release(&dsi_vdev->queue);
	mutex_destroy(&dsi_vdev->lock);
}
