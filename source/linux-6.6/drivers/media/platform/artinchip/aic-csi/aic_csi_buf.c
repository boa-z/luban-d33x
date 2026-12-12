// SPDX-License-Identifier: GPL-2.0-only
/*
 * The buffer management of ArtInChip CSI controller driver.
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

#include "aic_csi.h"

static u32 debug;
module_param(debug, uint, 0644);
MODULE_PARM_DESC(debug, "Debug level of CSI driver");

#define CSI_DEBUG_BUF		BIT(0)
#define CSI_DEBUG_STAT		BIT(1)
#define CSI_INFO(fmt, args...) \
	do { \
		if (debug & CSI_DEBUG_BUF) \
			pr_info(fmt, ##args); \
	} while (0)

#define BUF_IS_INVALID(index)	(((index) < 0) || ((index) >= CSI_MAX_BUF))

static inline struct aic_csi_buf *vb2_v4l2_to_csi_buffer(
					const struct vb2_v4l2_buffer *p)
{
	return container_of(p, struct aic_csi_buf, vb);
}

static inline struct aic_csi_buf *vb2_to_csi_buffer(const struct vb2_buffer *p)
{
	return vb2_v4l2_to_csi_buffer(to_vb2_v4l2_buffer(p));
}

static void aic_csi_show_stat(struct aic_csi_vdev *csi_vdev)
{
	static unsigned long start_tick[CSI_MAX_CH_NUM];
	struct aic_csi_stat *cur = &csi_vdev->stat;
	static u64 prev_err_sum[CSI_MAX_CH_NUM];
	u32 ch = csi_vdev->ch, thd = 1000;
	u64 err_sum = 0;

	if (!READ_ONCE(csi_vdev->streaming))
		return;

	if (debug & CSI_DEBUG_STAT)
		thd /= 10;

	if (!start_tick[ch])
		start_tick[ch] = jiffies;

	err_sum = cur->no_buf + cur->bad_cur + cur->bad_next + cur->not_active +
		cur->drop + cur->frame_err +
		cur->pkt_fatal + cur->pkt_err +
		cur->ipi_fifo_of + cur->ipi_fifo_uf + cur->wb_timeout;
	if (!err_sum || prev_err_sum[ch] == err_sum)
		return;

	if (err_sum % thd && time_is_after_jiffies(cur->timestamp + HZ * thd))
		return;

	pr_warn("[CSI][%ld s]: Dn %d, Up %d/%d, Dp %d, Nob %d(Bc %d - Bn %d - Na %d),\n"
		"  Frm e %d, PKT f %d, PKT e %d, "
		"IPI e %d(FIFO OF %d - UF %d), WB to %d\n",
		(jiffies - start_tick[ch]) / HZ,
		cur->done, cur->sequence, cur->update,
		cur->drop, cur->no_buf, cur->bad_cur, cur->bad_next, cur->not_active,
		cur->frame_err, cur->pkt_fatal, cur->pkt_err,
		cur->ipi_err, cur->ipi_fifo_of, cur->ipi_fifo_uf, cur->wb_timeout);
	cur->timestamp = jiffies;
	prev_err_sum[ch] = err_sum;
}

static int aic_csi_queue_setup(struct vb2_queue *vq,
			       unsigned int *nbuffers,
			       unsigned int *nplanes,
			       unsigned int sizes[],
			       struct device *alloc_devs[])
{
	struct aic_csi_vdev *csi_vdev = vb2_get_drv_priv(vq);
	struct aic_csi *csi = csi_vdev->csi;
	unsigned int num_planes = csi->fmt.num_planes;
	unsigned int i;

	if (*nplanes) {
		if (*nplanes != num_planes)
			return -EINVAL;

		for (i = 0; i < num_planes; i++)
			if (sizes[i] < csi->fmt.plane_fmt[i].sizeimage)
				return -EINVAL;
		return 0;
	}

	*nplanes = num_planes;
	for (i = 0; i < num_planes; i++)
		sizes[i] = csi->fmt.plane_fmt[i].sizeimage;

	return 0;
};

static int aic_csi_buf_prepare(struct vb2_buffer *vb)
{
	struct aic_csi_vdev *csi_vdev = vb2_get_drv_priv(vb->vb2_queue);
	struct aic_csi *csi = csi_vdev->csi;
	struct aic_csi_buf *buf = vb2_to_csi_buffer(vb);
	unsigned int i;

	for (i = 0; i < csi->fmt.num_planes; i++) {
		unsigned long size = csi->fmt.plane_fmt[i].sizeimage;

		if (vb2_plane_size(vb, i) < size) {
			dev_err(csi->dev, "buffer too small (%lu < %lu)\n",
				vb2_plane_size(vb, i), size);
			return -EINVAL;
		}

		vb2_set_plane_payload(vb, i, size);
		buf->paddr[i] = vb2_dma_contig_plane_dma_addr(vb, i);
	}

	return 0;
}

static int aic_csi_buf_reload(struct aic_csi *csi, u32 ch, struct aic_csi_buf *buf, char *who)
{
	struct aic_csi_vdev *csi_vdev = csi->csi_vdev[ch];
	struct vb2_v4l2_buffer *vb = &buf->vb;
	int index = vb->vb2_buf.index;

	dev_dbg(&csi_vdev->vdev.dev, "Ch%d %s: Set the buf %d to register", ch, who, index);
	/*
	 * We should never end up in a situation where we overwrite an
	 * already filled slot.
	 */
	if (WARN_ON(csi_vdev->vbuf[index]))
		return -EINVAL;

	csi_vdev->vbuf[index] = vb;

	aic_csi_update_buf_addr(csi, ch, buf);
	aic_csi_update_ctl(csi, ch);
	return 0;
}

static void aic_csi_buf_mark_done(struct aic_csi *csi, u32 ch,
				  struct vb2_v4l2_buffer *vb,
				  unsigned int sequence, u32 err)
{
	struct aic_csi_vdev *csi_vdev = csi->csi_vdev[ch];
	struct device *dev = &csi_vdev->vdev.dev;
	int index = vb->vb2_buf.index;

	dev_dbg(dev, "Ch%d: Mark the buf %d done\n\n", ch, index);
	if (!csi_vdev->vbuf[index]) {
		dev_dbg(dev, "Ch%d: Buffer %d was empty!\n", ch, index);
		return;
	}

	vb = csi_vdev->vbuf[index];
	vb->field = csi->fmt.field;
	vb->sequence = sequence;
	vb->vb2_buf.timestamp = ktime_get_ns();
	if (err)
		vb2_buffer_done(&vb->vb2_buf, VB2_BUF_STATE_ERROR);
	else
		vb2_buffer_done(&vb->vb2_buf, VB2_BUF_STATE_DONE);

	csi_vdev->vbuf[index] = NULL;
}

static int aic_csi_frame_done(struct aic_csi *csi, u32 ch, u32 err)
{
	struct aic_csi_vdev *csi_vdev = csi->csi_vdev[ch];
	struct aic_csi_stat *stat = &csi_vdev->stat;
	struct device *dev = &csi_vdev->vdev.dev;
	struct aic_csi_buf *cur_buf;
	static bool need_skip;

	if (need_skip) {
		need_skip = false;
		return 0;
	}
	if (list_empty(&csi_vdev->buf_list)) {
		CSI_INFO("[CSI Ch%d] done: No buf available!\n", ch);
		stat->no_buf++;
		aic_csi_show_stat(csi_vdev);
		return 0;
	}

	cur_buf = list_first_entry(&csi_vdev->buf_list, struct aic_csi_buf, list);
	dev_dbg(dev, "Ch%d done: cur: index %d, hw_using %d\n",
		ch, cur_buf->vb.vb2_buf.index, cur_buf->hw_using);
	if (BUF_IS_INVALID(cur_buf->vb.vb2_buf.index)) {
		dev_err(dev, "Ch%d: Invalid buf %d\n",
			ch, cur_buf->vb.vb2_buf.index);
		return -1;
	}

	/* If cur_buf is a new one queued, CSI should use it first */
	if (!cur_buf->hw_using) {
		CSI_INFO("[CSI Ch%d] Buf %d is free just now\n",
			 ch, cur_buf->vb.vb2_buf.index);
		cur_buf->hw_using = true;
		aic_csi_buf_reload(csi, ch, cur_buf, "Done");
		stat->sequence++;
		need_skip = true;
		return 0;
	}

	/* Report the current buffer as done */
	list_del(&cur_buf->list);
	aic_csi_buf_mark_done(csi, ch, &cur_buf->vb, stat->sequence, err);

	if (!READ_ONCE(csi_vdev->streaming))
		complete(&csi_vdev->finished);
	return 0;
}

static int aic_csi_update_addr(struct aic_csi *csi, u32 ch)
{
	struct aic_csi_vdev *csi_vdev = csi->csi_vdev[ch];
	struct aic_csi_stat *stat = &csi_vdev->stat;
	struct device *dev = &csi_vdev->vdev.dev;
	struct aic_csi_buf *cur_buf;
	struct aic_csi_buf *next_buf;

	if (!READ_ONCE(csi_vdev->streaming))
		return 0;

	if (list_empty(&csi_vdev->buf_list)) {
		stat->no_buf++;
		aic_csi_show_stat(csi_vdev);
		return -1;
	}

	cur_buf = list_first_entry(&csi_vdev->buf_list, struct aic_csi_buf, list);
	dev_dbg(dev, "Ch%d update: cur: index %d, hw_using %d\n",
		ch, cur_buf->vb.vb2_buf.index, cur_buf->hw_using);
	if (BUF_IS_INVALID(cur_buf->vb.vb2_buf.index)) {
		stat->bad_cur++;
		aic_csi_show_stat(csi_vdev);
		return -1;
	}

	if (!cur_buf->hw_using) {
		stat->not_active++;
		aic_csi_show_stat(csi_vdev);
		return -1;
	}

	if (cur_buf == list_last_entry(&csi_vdev->buf_list, struct aic_csi_buf,
				       list)) {
		dev_warn(dev, "Ch%d update: It's the last buf!\n", ch);
		return 0;
	}
	next_buf = list_next_entry(cur_buf, list);
	if (!next_buf || BUF_IS_INVALID(next_buf->vb.vb2_buf.index)) {
		stat->bad_next++;
		aic_csi_show_stat(csi_vdev);
		return -1;
	}
	dev_dbg(dev, "Ch%d update: Next: index %d, hw_using %d\n",
		ch, next_buf->vb.vb2_buf.index, next_buf->hw_using);

	/* HW can use the next buf as output. */
	if (!next_buf->hw_using) {
		next_buf->hw_using = true;
		aic_csi_buf_reload(csi, ch, next_buf, "Update");
		stat->sequence++;
	} else {
		if (stat->sequence == 1)
			return 0;

		stat->drop++;
		aic_csi_show_stat(csi_vdev);
		/* This should not happened! */
		CSI_INFO("[CSI Ch%d] HW is using two buf %d & %d\n",
			 ch, cur_buf->vb.vb2_buf.index, next_buf->vb.vb2_buf.index);
		return -1;
	}

	return 0;
}

static void aic_csi_buf_queue(struct vb2_buffer *vb)
{
	struct aic_csi_vdev *csi_vdev = vb2_get_drv_priv(vb->vb2_queue);
	struct aic_csi_buf *buf = vb2_to_csi_buffer(vb);
	unsigned long flags;

	dev_dbg(&csi_vdev->vdev.dev, "Ch%d: Q buf %d\n", csi_vdev->ch, buf->vb.vb2_buf.index);

	spin_lock_irqsave(&csi_vdev->qlock, flags);
	buf->hw_using = false;
	list_add_tail(&buf->list, &csi_vdev->buf_list);
	spin_unlock_irqrestore(&csi_vdev->qlock, flags);
}

static void aic_csi_return_all_buffers(struct aic_csi_vdev *csi_vdev,
				       enum vb2_buffer_state state)
{
	struct aic_csi_buf *buf, *node;
	int i;

	list_for_each_entry_safe(buf, node, &csi_vdev->buf_list, list) {
		vb2_buffer_done(&buf->vb.vb2_buf, state);
		buf->hw_using = false;
		list_del(&buf->list);
	}

	for (i = 0; i < CSI_MAX_BUF; i++) {
		if (!csi_vdev->vbuf[i])
			continue;

		csi_vdev->vbuf[i] = NULL;
	}
}

static int aic_csi_dphy_setup(struct aic_csi *csi)
{
	struct phy_configure_opts_mipi_dphy *dphy_cfg = &csi->dphy_opts.mipi_dphy;
	struct v4l2_subdev *subdev = csi->src_subdev;
	struct v4l2_ctrl *ctrl = NULL;
	unsigned long pixel_rate = 0;
	u32 bpp = 0;
	int ret;

	ctrl = v4l2_ctrl_find(subdev->ctrl_handler, V4L2_CID_PIXEL_RATE);
	if (!ctrl) {
		dev_err(csi->dev, "Cannot find sensor pixel rate!\n");
		return -1;
	}

	pixel_rate = (unsigned long)v4l2_ctrl_g_ctrl_int64(ctrl);
	if (!pixel_rate) {
		dev_err(csi->dev, "Sensor pixel rate is zero!\n");
		return -1;
	}

	/* Select MIPI_CSI as the owner of D-PHY0 in SYSCFG */
	if (csi->syscfg) {
		ret = regmap_update_bits(csi->syscfg, SYSCFG_MIPI_DPHY_CFG,
					 MIPI_DPHY0_SEL, MIPI_DPHY0_SEL);
		if (ret) {
			dev_err(csi->dev, "Failed to select D-PHY for CSI\n");
			return -1;
		}
	}

	if (phy_init(csi->dphy)) {
		dev_err(csi->dev, "Failed to init dphy %s\n", dev_name(&csi->dphy->dev));
		return -1;
	}

	bpp = aic_csi_fmt_to_bpp(csi->cfg.input_fmt);
	phy_mipi_dphy_get_default_config(pixel_rate, bpp, csi->cfg.data_lanes, dphy_cfg);
	dev_info(csi->dev, "DPHY config: pixclk %ld MHz, BPP %d, %d lanes, HS clk %lu MHz\n",
		 pixel_rate / MHZ, bpp, csi->cfg.data_lanes,
		 dphy_cfg->hs_clk_rate / MHZ);

	aic_csi_dphy_poweron(csi);
	aic_csi_dphy_reset(csi);

	if (phy_configure(csi->dphy, &csi->dphy_opts)) {
		dev_err(csi->dev, "Failed to configure MIPI DPHY\n");
		/* phy_init() above succeeded, undo it before bailing out */
		phy_exit(csi->dphy);
		return -1;
	}

	return 0;
}

static int aic_csi_start_streaming(struct vb2_queue *vq, unsigned int count)
{
	struct aic_csi_vdev *csi_vdev = vb2_get_drv_priv(vq);
	struct aic_csi *csi = csi_vdev->csi;
	struct aic_csi_buf *buf;
	u32 ch = csi_vdev->ch;
	unsigned long flags;
	int ret = 0;

	dev_dbg(&csi_vdev->vdev.dev, "Ch%d: Starting capture\n", ch);

	csi_vdev->stat.timestamp = jiffies;
	csi_vdev->stat.sequence = 0;
	ret = aic_csi_dphy_setup(csi);
	if (ret < 0)
		goto err_clear_dma_queue;

	ret = video_device_pipeline_start(&csi_vdev->vdev, &csi_vdev->vdev.pipe);
	if (ret < 0)
		goto err_dphy_exit;

	spin_lock_irqsave(&csi_vdev->qlock, flags);

	aic_csi_set_cfg(csi, ch);

	aic_csi_clr_int_main(csi);

	/* Prepare our buffers in hardware */
	buf = list_first_entry(&csi_vdev->buf_list, struct aic_csi_buf, list);
	buf->hw_using = true;
	ret = aic_csi_buf_reload(csi, ch, buf, "Start");
	if (ret) {
		spin_unlock_irqrestore(&csi_vdev->qlock, flags);
		goto err_disable_pipeline;
	}

	aic_csi_capture_start(csi, ch);
	aic_csi_update_ctl(csi, ch);

	spin_unlock_irqrestore(&csi_vdev->qlock, flags);


	ret = v4l2_subdev_call(csi->src_subdev, video, s_stream, 1);
	if (ret < 0 && ret != -ENOIOCTLCMD)
		goto err_disable_device;


	aic_csi_ipi_enable(csi, true);
	WRITE_ONCE(csi_vdev->streaming, true);
	aic_csi_enable_int(csi, ch, true);
	aic_csi_wb_enable(csi, true);

	return 0;


err_disable_device:
	aic_csi_capture_stop(csi, ch);
	aic_csi_update_ctl(csi, ch);

err_disable_pipeline:
	video_device_pipeline_stop(&csi_vdev->vdev);

err_dphy_exit:
	/* dphy_setup() succeeded here, so its phy_init() must be balanced */
	phy_exit(csi->dphy);

err_clear_dma_queue:
	spin_lock_irqsave(&csi_vdev->qlock, flags);
	aic_csi_return_all_buffers(csi_vdev, VB2_BUF_STATE_QUEUED);
	spin_unlock_irqrestore(&csi_vdev->qlock, flags);

	return ret;
}

void aic_csi_wait_streaming(struct aic_csi_vdev *csi_vdev)
{
	struct device *dev = &csi_vdev->vdev.dev;

	if (!READ_ONCE(csi_vdev->streaming))
		return;

	WRITE_ONCE(csi_vdev->streaming, false);
	dev_dbg(dev, "Ch%d: Wait streaming done\n", csi_vdev->ch);
	if (wait_for_completion_timeout(&csi_vdev->finished, msecs_to_jiffies(200)) == 0)
		dev_warn(dev, "Ch%d: Wait for stop streaming timeout!\n", csi_vdev->ch);
}

static void aic_csi_stop_streaming(struct vb2_queue *vq)
{
	struct aic_csi_vdev *csi_vdev = vb2_get_drv_priv(vq);
	struct aic_csi *csi = csi_vdev->csi;
	u32 ch = csi_vdev->ch;
	unsigned long flags;

	dev_dbg(&csi_vdev->vdev.dev, "Ch%d: Stopping capture\n", ch);
	aic_csi_wait_streaming(csi_vdev);

	aic_csi_enable_int(csi, ch, false);
	aic_csi_capture_stop(csi, ch);
	aic_csi_ipi_enable(csi, false);
	aic_csi_wb_enable(csi, false);
	aic_csi_update_ctl(csi, ch);

	/* Release all active buffers */
	spin_lock_irqsave(&csi_vdev->qlock, flags);
	aic_csi_return_all_buffers(csi_vdev, VB2_BUF_STATE_ERROR);
	spin_unlock_irqrestore(&csi_vdev->qlock, flags);

	video_device_pipeline_stop(&csi_vdev->vdev);

	v4l2_subdev_call(csi->src_subdev, video, s_stream, 0);

	/* Balance the phy_init() done in aic_csi_dphy_setup() */
	phy_exit(csi->dphy);
}

static const struct vb2_ops aic_csi_qops = {
	.queue_setup		= aic_csi_queue_setup,
	.buf_prepare		= aic_csi_buf_prepare,
	.buf_queue		= aic_csi_buf_queue,
	.start_streaming	= aic_csi_start_streaming,
	.stop_streaming		= aic_csi_stop_streaming,
	.wait_prepare		= vb2_ops_wait_prepare,
	.wait_finish		= vb2_ops_wait_finish,
};

static void aic_csi_check_phy_err(struct aic_csi *csi, s32 main)
{
	s32 sta = aic_csi_clr_int_phy_err(csi);

	csi->csi_vdev[0]->stat.pkt_fatal++;
	CSI_INFO("[CSI] PHY error! %#x - %#x\n", main, sta);
	if (sta & CSI_IRQ_PHY_ERR_ECC)
		CSI_INFO("[CSI] PHY: ECC error!\n");
	if (sta & CSI_IRQ_PHY_ERR_VC_CRC(0))
		CSI_INFO("[CSI] VC0: CRC error!\n");
	if (sta & CSI_IRQ_PHY_ERR_LANE_START(0))
		CSI_INFO("[CSI] Lane0: Start error!\n");
}

irqreturn_t aic_csi_isr(int irq, void *data)
{
	struct aic_csi *csi = data;
	u32 sta, main_sta, err = 0;
	int i = 0;

	sta = aic_csi_clr_int_wb(csi, 0);
	for (i = 0; i < csi->ch_num; i++) {
		struct aic_csi_vdev *csi_vdev = csi->csi_vdev[i];
		struct aic_csi_stat *stat;
		struct device *dev;

		if (unlikely(!csi_vdev)) {
			pr_err("Strangely! Ch%d does not inited!\n", i);
			continue;
		}
		stat = &csi_vdev->stat;
		dev = &csi_vdev->vdev.dev;

		dev_dbg(dev, "Ch%d: IRQ WB status %#x, sequence %d\n",
			i, sta, stat->sequence);
		if (sta & CSI_WB_INT_CH_TIMEOUT(i)) {
			aic_csi_clr_fifo(csi);
			CSI_INFO("[CSI Ch%d] WB timeout! %#x\n", i, sta);
			stat->wb_timeout++;
			aic_csi_show_stat(csi_vdev);
			break;
		}
		if (sta & CSI_WB_INT_CH_FINISH_DONE(i)) {
			if (err)
				aic_csi_clr_fifo(csi);

			spin_lock(&csi_vdev->qlock);
			if (aic_csi_frame_done(csi, i, err))
				dev_warn(dev, "Ch%d: Failed to complete buf\n", i);
			spin_unlock(&csi_vdev->qlock);
			stat->done++;
		}
		if (sta & CSI_WB_INT_CH_LINEMEET(i)) {
			spin_lock(&csi_vdev->qlock);
			if (aic_csi_update_addr(csi, i))
				CSI_INFO("[CSI Ch%d] Failed to update buf\n", i);
			spin_unlock(&csi_vdev->qlock);
			stat->update++;
		}
	}

	main_sta = aic_csi_clr_int_main(csi);
	if (main_sta || sta == 0)
		dev_dbg(csi->dev, "IRQ main status %#x - %#x\n", main_sta, sta);

	if (main_sta & CSI_IRQ_ST_MAIN_PHY_ERR) {
		aic_csi_check_phy_err(csi, main_sta);
		err = 1;
	}
	if (main_sta & CSI_IRQ_ST_MAIN_PKT_ERR) {
		csi->csi_vdev[0]->stat.pkt_err++;
		CSI_INFO("[CSI] Packet error! %#x\n", main_sta);
		err = 1;
	}
	if (main_sta & CSI_IRQ_ST_MAIN_FRAME_ERR) {
		csi->csi_vdev[0]->stat.frame_err++;
		CSI_INFO("[CSI] Frame error! %#x\n", main_sta);
		err = 1;
	}

	return IRQ_HANDLED;
}

int aic_csi_buf_register(struct aic_csi *csi, u32 ch)
{
	struct aic_csi_vdev *csi_vdev = csi->csi_vdev[ch];
	struct vb2_queue *q = &csi_vdev->queue;
	int ret;
	int i;

	spin_lock_init(&csi_vdev->qlock);
	mutex_init(&csi_vdev->lock);
	init_completion(&csi_vdev->finished);

	INIT_LIST_HEAD(&csi_vdev->buf_list);
	for (i = 0; i < CSI_MAX_BUF; i++)
		csi_vdev->vbuf[i] = NULL;

	q->min_buffers_needed = CSI_MIN_BUF;
	q->type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
	q->io_modes = VB2_MMAP;
	q->lock = &csi_vdev->lock;
	q->drv_priv = csi_vdev;
	q->buf_struct_size = sizeof(struct aic_csi_buf);
	q->ops = &aic_csi_qops;
	q->mem_ops = &vb2_dma_contig_memops;
	q->timestamp_flags = V4L2_BUF_FLAG_TIMESTAMP_MONOTONIC;
	q->dev = &csi_vdev->vdev.dev;

	ret = vb2_queue_init(q);
	if (ret < 0) {
		dev_err(&csi_vdev->vdev.dev, "failed to initialize VB2 queue\n");
		goto err_free_mutex;
	}

	return 0;

err_free_mutex:
	mutex_destroy(&csi_vdev->lock);
	return ret;
}

void aic_csi_buf_unregister(struct aic_csi *csi, u32 ch)
{
	struct aic_csi_vdev *csi_vdev = csi->csi_vdev[ch];

	vb2_queue_release(&csi_vdev->queue);
	mutex_destroy(&csi_vdev->lock);
}
