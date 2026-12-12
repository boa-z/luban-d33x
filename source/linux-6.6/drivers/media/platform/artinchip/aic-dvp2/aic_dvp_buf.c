// SPDX-License-Identifier: GPL-2.0-only
/*
 * The buffer management of ArtInChip DVP controller driver.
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

#include "aic_dvp.h"

#define DVP_FIRST_BUF		0
#define BUF_IS_INVALID(index)	(((index) < 0) || ((index) >= DVP_MAX_BUF))

static u32 debug;
module_param(debug, uint, 0644);
MODULE_PARM_DESC(debug, "Debug level of DVP driver");
static u32 interlaced;
module_param(interlaced, uint, 0644);
MODULE_PARM_DESC(interlaced, "Enable the interlaced mode DVP");
static u32 ignore_loss;
module_param(ignore_loss, uint, 0644);
MODULE_PARM_DESC(ignore_loss, "Ignore the buffer loss during DVP streaming");

#define DVP_DEBUG_BUF		BIT(0)
#define DVP_DEBUG_STAT		BIT(1)
#define DVP_INFO(fmt, args...) \
	do { \
		if (debug & DVP_DEBUG_BUF) \
			pr_info(fmt, ##args); \
	} while (0)

static inline struct aic_dvp_buf *
vb2_v4l2_to_dvp_buffer(const struct vb2_v4l2_buffer *p)
{
	return container_of(p, struct aic_dvp_buf, vb);
}

static inline struct aic_dvp_buf *vb2_to_dvp_buffer(const struct vb2_buffer *p)
{
	return vb2_v4l2_to_dvp_buffer(to_vb2_v4l2_buffer(p));
}

static void aic_dvp_show_stat(struct aic_dvp_vdev *dvp_vdev)
{
	static unsigned long start_tick[DVP_MAX_CH_NUM];
	struct aic_dvp_stat *cur = &dvp_vdev->stat;
	static u64 prev_err_sum[DVP_MAX_CH_NUM];
	struct aic_dvp_buf *buf;
	u32 ch = dvp_vdev->ch, thd = 1000, queued = 0;
	u64 err_sum = 0;

	if (!dvp_vdev->streaming)
		return;

	if (debug & DVP_DEBUG_STAT)
		thd /= 10;

	if (!start_tick[ch])
		start_tick[ch] = jiffies;

	err_sum = cur->no_buf + cur->bad_cur + cur->bad_next + cur->not_active +
			cur->drop + cur->ver_chg + cur->hor_chg +
			cur->full + cur->xy_code_err;
	if (!err_sum || prev_err_sum[ch] == err_sum)
		return;

	if (err_sum % thd && time_is_after_jiffies(cur->timestamp + HZ * thd))
		return;

	pr_warn("[DVP%d][%ld s]: Dn %d, Up %d/%d, Dp %d(V %d - H %d), "
		"Nob %d(Bc %d - Bn %d - Na %d), Fu %d, XY %d\n",
		ch, (jiffies - start_tick[ch]) / HZ,
		cur->done, cur->sequence, cur->update,
		cur->drop, cur->ver_chg, cur->hor_chg,
		cur->no_buf, cur->bad_cur, cur->bad_next, cur->not_active,
		cur->full, cur->xy_code_err);

	list_for_each_entry(buf, &dvp_vdev->buf_list, list)
		queued++;

	pr_warn("[DVP%d] buf_list(%d):", ch, queued);
	list_for_each_entry(buf, &dvp_vdev->buf_list, list) {
		bool head = (buf == list_first_entry(&dvp_vdev->buf_list,
						     struct aic_dvp_buf, list));
		if (head)
			pr_cont(" [%d:%s]", buf->vb.vb2_buf.index,
				buf->dvp_using ? "using" : "free");
		else
			pr_cont(" %d:%s", buf->vb.vb2_buf.index,
				buf->dvp_using ? "using" : "free");
	}
	pr_cont("\n");

	cur->timestamp = jiffies;
	prev_err_sum[ch] = err_sum;
}

static int aic_dvp_queue_setup(struct vb2_queue *vq,
			       unsigned int *nbuffers,
			       unsigned int *nplanes,
			       unsigned int sizes[],
			       struct device *alloc_devs[])
{
	struct aic_dvp_vdev *dvp_vdev = vb2_get_drv_priv(vq);
	struct aic_dvp *dvp = dvp_vdev->dvp;
	unsigned int num_planes = dvp->fmt.num_planes;
	unsigned int i;

	if (*nplanes) {
		if (*nplanes != num_planes)
			return -EINVAL;

		for (i = 0; i < num_planes; i++)
			if (sizes[i] < dvp->fmt.plane_fmt[i].sizeimage)
				return -EINVAL;
		return 0;
	}

	*nplanes = num_planes;
	for (i = 0; i < num_planes; i++)
		sizes[i] = dvp->fmt.plane_fmt[i].sizeimage;

	return 0;
};

static int aic_dvp_buf_prepare(struct vb2_buffer *vb)
{
	struct aic_dvp_vdev *dvp_vdev = vb2_get_drv_priv(vb->vb2_queue);
	struct aic_dvp *dvp = dvp_vdev->dvp;
	struct aic_dvp_buf *buf = vb2_to_dvp_buffer(vb);
	unsigned int i;

	for (i = 0; i < dvp->fmt.num_planes; i++) {
		unsigned long size = dvp->fmt.plane_fmt[i].sizeimage;

		if (vb2_plane_size(vb, i) < size) {
			dev_err(&dvp_vdev->vdev.dev, "Ch%d: buffer too small (%lu < %lu)\n",
				dvp_vdev->ch, vb2_plane_size(vb, i), size);
			return -EINVAL;
		}

		vb2_set_plane_payload(vb, i, size);
		buf->paddr[i] = vb2_dma_contig_plane_dma_addr(vb, i);
	}

	return 0;
}

static int aic_dvp_buf_reload(struct aic_dvp *dvp, u32 ch, struct aic_dvp_buf *buf, char *who)
{
	struct aic_dvp_vdev *dvp_vdev = dvp->dvp_vdev[ch];
	struct vb2_v4l2_buffer *vb = &buf->vb;
	int index = vb->vb2_buf.index;

	dev_dbg(&dvp_vdev->vdev.dev, "Ch%d %s: Set the buf %d to register", ch, who, index);
	/*
	 * We should never end up in a situation where we overwrite an
	 * already filled slot.
	 */
	if (WARN_ON(dvp_vdev->vbuf[index]))
		return -EINVAL;

	dvp_vdev->vbuf[index] = vb;

	aic_dvp_update_buf_addr(dvp, ch, buf, 0);
	aic_dvp_update_ctl(dvp, ch);
	return 0;
}

static void aic_dvp_buf_mark_done(struct aic_dvp *dvp, u32 ch,
				  struct vb2_v4l2_buffer *vb,
				  unsigned int sequence, u32 err)
{
	struct aic_dvp_vdev *dvp_vdev = dvp->dvp_vdev[ch];
	struct device *dev = &dvp_vdev->vdev.dev;
	int index = vb->vb2_buf.index;

	dev_dbg(dev, "Ch%d: Mark the buf %d done", ch, index);
	if (!dvp_vdev->vbuf[index]) {
		dev_dbg(dev, "Ch%d: Buffer %d was empty!\n", ch, index);
		return;
	}

	vb = dvp_vdev->vbuf[index];
	vb->field = dvp->fmt.field;
	vb->sequence = sequence;
	vb->vb2_buf.timestamp = ktime_get_ns();
	if (err)
		vb2_buffer_done(&vb->vb2_buf, VB2_BUF_STATE_ERROR);
	else
		vb2_buffer_done(&vb->vb2_buf, VB2_BUF_STATE_DONE);

	dvp_vdev->vbuf[index] = NULL;
}

static int aic_dvp_top_field_done(struct aic_dvp *dvp, u32 ch, u32 err)
{
	struct aic_dvp_vdev *dvp_vdev = dvp->dvp_vdev[ch];
	struct aic_dvp_stat *stat = &dvp_vdev->stat;
	struct device *dev = &dvp_vdev->vdev.dev;
	struct aic_dvp_buf *cur_buf = NULL;

	if (list_empty(&dvp_vdev->buf_list)) {
		DVP_INFO("%s() [DVP Ch%d] No buf available!\n", __func__, ch);
		stat->no_buf++;
		aic_dvp_show_stat(dvp_vdev);
		return 0;
	}

	cur_buf = list_first_entry(&dvp_vdev->buf_list, struct aic_dvp_buf, list);
	dev_dbg(dev, "%s() - Ch%d: cur: index %d, dvp_using %d\n",
		__func__, ch, cur_buf->vb.vb2_buf.index, cur_buf->dvp_using);
	if (BUF_IS_INVALID(cur_buf->vb.vb2_buf.index)) {
		dev_err(dev, "%s() - Ch%d: Invalid buf %d\n",
			__func__, ch, cur_buf->vb.vb2_buf.index);
		return -1;
	}

	dev_dbg(dev, "Ch%d: Add offset %d of cur buf %d", ch,
		dvp->cfg.stride[0], cur_buf->vb.vb2_buf.index);

	aic_dvp_update_buf_addr(dvp, ch, cur_buf, dvp->cfg.stride[0]);
	aic_dvp_update_ctl(dvp, ch);
	stat->sequence++;
	return 0;
}

static int aic_dvp_frame_done(struct aic_dvp *dvp, u32 ch, u32 err)
{
	struct aic_dvp_vdev *dvp_vdev = dvp->dvp_vdev[ch];
	struct aic_dvp_stat *stat = &dvp_vdev->stat;
	struct video_device *vdev = &dvp_vdev->vdev;
	struct aic_dvp_buf *cur_buf = NULL;
	struct device *dev = &vdev->dev;

	if (stat->need_skip) {
		stat->need_skip = false;
		return 0;
	}
	if (list_empty(&dvp_vdev->buf_list)) {
		if (!ignore_loss) {
			DVP_INFO("[DVP Ch%d] done: No buf available!\n", ch);
			stat->no_buf++;
			aic_dvp_show_stat(dvp_vdev);
		}
		return 0;
	}

	cur_buf = list_first_entry(&dvp_vdev->buf_list, struct aic_dvp_buf, list);
	dev_dbg(dev, "Ch%d done: cur: index %d, dvp_using %d\n",
		ch, cur_buf->vb.vb2_buf.index, cur_buf->dvp_using);
	if (BUF_IS_INVALID(cur_buf->vb.vb2_buf.index)) {
		if (!dvp_vdev->streaming)
			return 0;

		dev_err(dev, "Ch%d done: Invalid buf %d\n",
			ch, cur_buf->vb.vb2_buf.index);
		return -1;
	}

	/* If cur_buf is a new one queued, DVP should use it first */
	if (!cur_buf->dvp_using) {
		DVP_INFO("[DVP Ch%d] done: Good! Buf %d is free again\n",
			 ch, cur_buf->vb.vb2_buf.index);
		cur_buf->dvp_using = true;
		aic_dvp_buf_reload(dvp, ch, cur_buf, "done");
		stat->sequence++;
		stat->need_skip = true;
		return 0;
	}

	/* If cur_buf is the last one in the list, DVP should keep it in buf_list.*/
	if (cur_buf == list_last_entry(&dvp_vdev->buf_list, struct aic_dvp_buf, list)) {
		dev_warn(dev, "Ch%d done: It's the last buf %d, keep in buf list\n",
			ch, cur_buf->vb.vb2_buf.index);
		return 0;
	}

	/* Report the current buffer as done */
	list_del(&cur_buf->list);
	aic_dvp_buf_mark_done(dvp, ch, &cur_buf->vb, stat->sequence, err);

	if (!dvp_vdev->streaming)
		complete(&dvp_vdev->finished);

	return 0;
}

static int aic_dvp_update_addr(struct aic_dvp *dvp, u32 ch)
{
	struct aic_dvp_vdev *dvp_vdev = dvp->dvp_vdev[ch];
	struct aic_dvp_stat *stat = &dvp_vdev->stat;
	struct video_device *vdev = &dvp_vdev->vdev;
	struct device *dev = &vdev->dev;
	struct aic_dvp_buf *next_buf;
	struct aic_dvp_buf *cur_buf;

	if (!dvp_vdev->streaming)
		return 0;

	if (list_empty(&dvp_vdev->buf_list)) {
		if (!ignore_loss) {
			stat->no_buf++;
			aic_dvp_show_stat(dvp_vdev);
		}
		return -1;
	}

	cur_buf = list_first_entry(&dvp_vdev->buf_list, struct aic_dvp_buf, list);
	dev_dbg(dev, "Ch%d update: cur: index %d, dvp_using %d\n",
		ch, cur_buf->vb.vb2_buf.index, cur_buf->dvp_using);
	if (BUF_IS_INVALID(cur_buf->vb.vb2_buf.index)) {
		stat->bad_cur++;
		aic_dvp_show_stat(dvp_vdev);
		return -1;
	}

	if (!cur_buf->dvp_using) {
		/*
		 * The head buffer was queued but never armed. frame_done() is
		 * the usual place to arm it, but it cannot run while the
		 * hardware has stopped raising FRAME_DONE - and having no
		 * valid next address is exactly why the hardware stopped.
		 * Waiting for frame_done() here would deadlock, so arm it
		 * now with the same steps the next_buf path below uses.
		 */
		stat->not_active++;
		cur_buf->dvp_using = true;
		aic_dvp_buf_reload(dvp, ch, cur_buf, "update");
		stat->sequence++;
		aic_dvp_show_stat(dvp_vdev);
		return 0;
	}

	if (cur_buf == list_last_entry(&dvp_vdev->buf_list, struct aic_dvp_buf,
				       list)) {
		if (!ignore_loss)
			DVP_INFO("[DVP Ch%d] update: It's the last buf!\n", ch);
		return 0;
	}
	next_buf = list_next_entry(cur_buf, list);
	if (!next_buf || BUF_IS_INVALID(next_buf->vb.vb2_buf.index)) {
		stat->bad_next++;
		aic_dvp_show_stat(dvp_vdev);
		return -1;
	}
	dev_dbg(dev, "Ch%d update: Next: index %d, dvp_using %d\n",
		ch, next_buf->vb.vb2_buf.index, next_buf->dvp_using);

	/* DVP can use the next buf as output. */
	if (!next_buf->dvp_using) {
		next_buf->dvp_using = true;
		aic_dvp_buf_reload(dvp, ch, next_buf, "update");
		stat->sequence++;
	} else {
		if (stat->sequence == 1)
			return 0;

		stat->drop++;
		aic_dvp_show_stat(dvp_vdev);
		DVP_INFO("[DVP Ch%d] update: DVP is using two buf %d & %d\n",
			 ch, cur_buf->vb.vb2_buf.index, next_buf->vb.vb2_buf.index);
		return -1;
	}

	return 0;
}

static void aic_dvp_buf_queue(struct vb2_buffer *vb)
{
	struct aic_dvp_vdev *dvp_vdev = vb2_get_drv_priv(vb->vb2_queue);
	struct aic_dvp_buf *buf = vb2_to_dvp_buffer(vb);
	unsigned long flags;

	dev_dbg(&dvp_vdev->vdev.dev, "Ch%d: Q buf %d\n", dvp_vdev->ch, buf->vb.vb2_buf.index);

	spin_lock_irqsave(&dvp_vdev->qlock, flags);
	buf->dvp_using = false;
	list_add_tail(&buf->list, &dvp_vdev->buf_list);
	spin_unlock_irqrestore(&dvp_vdev->qlock, flags);
}

static void aic_dvp_return_all_buffers(struct aic_dvp_vdev *dvp_vdev,
				       enum vb2_buffer_state state)
{
	int i;
	struct aic_dvp_buf *buf, *node;

	list_for_each_entry_safe(buf, node, &dvp_vdev->buf_list, list) {
		vb2_buffer_done(&buf->vb.vb2_buf, state);
		buf->dvp_using = false;
		list_del(&buf->list);
	}

	for (i = 0; i < DVP_MAX_BUF; i++) {
		if (!dvp_vdev->vbuf[i])
			continue;

		dvp_vdev->vbuf[i] = NULL;
	}
}

static int aic_dvp_start_streaming(struct vb2_queue *vq, unsigned int count)
{
	struct aic_dvp_vdev *dvp_vdev = vb2_get_drv_priv(vq);
	struct aic_dvp *dvp = dvp_vdev->dvp;
	struct aic_dvp_buf *buf;
	u32 ch = dvp_vdev->ch;
	unsigned long flags;
	int ret = 0;

	dvp_vdev->stat.timestamp = jiffies;
	dvp_vdev->stat.sequence = 0;
	dvp_vdev->stat.need_skip = false;

	dvp->cfg.field = interlaced ? V4L2_FIELD_INTERLACED : 0;
	if (V4L2_FIELD_IS_INTERLACED(dvp->cfg.field))
		aic_dvp_field_tag_clr(ch);

	mutex_lock(&dvp->lock);
	dev_info(&dvp_vdev->vdev.dev, "Ch%d: Start stream, count %d\n",
		 dvp_vdev->ch, dvp->stream_cnt);

	if (!dvp->stream_cnt++) {
		mutex_unlock(&dvp->lock);
		ret = video_device_pipeline_start(&dvp_vdev->vdev, &dvp_vdev->vdev.pipe);
		if (ret < 0)
			goto err_clear_dma_queue;

		mutex_lock(&dvp->lock);
		aic_dvp_set_cfg(dvp);
	}
	mutex_unlock(&dvp->lock);

	spin_lock_irqsave(&dvp_vdev->qlock, flags);

	aic_dvp_set_size(dvp, ch);
	aic_dvp_set_pol(dvp, ch);
	hal_dvp_record_mode(dvp, ch);

	aic_dvp_clr_int(dvp, ch);
	aic_dvp_enable_int(dvp, ch, 1);

	/* Prepare our buffers in hardware */
	buf = list_first_entry(&dvp_vdev->buf_list, struct aic_dvp_buf, list);
	buf->dvp_using = true;
	ret = aic_dvp_buf_reload(dvp, ch, buf, "start");
	if (ret) {
		spin_unlock_irqrestore(&dvp_vdev->qlock, flags);
		goto err_disable_pipeline;
	}

	aic_dvp_capture_start(dvp, ch);
	aic_dvp_update_ctl(dvp, ch);
	spin_unlock_irqrestore(&dvp_vdev->qlock, flags);

	ret = v4l2_subdev_call(dvp->sensor_subdev, video, s_stream, 1);
	if (ret < 0 && ret != -ENOIOCTLCMD)
		goto err_disable_device;

	spin_lock_irqsave(&dvp_vdev->qlock, flags);
	dvp_vdev->streaming = true;
	spin_unlock_irqrestore(&dvp_vdev->qlock, flags);
	return 0;

err_disable_device:
	aic_dvp_capture_stop(dvp, ch);
	aic_dvp_update_ctl(dvp, ch);

err_disable_pipeline:
	if (dvp->stream_cnt == 1)
		video_device_pipeline_stop(&dvp_vdev->vdev);

err_clear_dma_queue:
	spin_lock_irqsave(&dvp_vdev->qlock, flags);
	aic_dvp_return_all_buffers(dvp_vdev, VB2_BUF_STATE_QUEUED);
	spin_unlock_irqrestore(&dvp_vdev->qlock, flags);

	mutex_lock(&dvp->lock);
	dvp->stream_cnt--;
	mutex_unlock(&dvp->lock);
	return ret;
}

void aic_dvp_wait_streaming(struct aic_dvp_vdev *dvp_vdev)
{
	if (!dvp_vdev->streaming)
		return;

	dvp_vdev->streaming = false;
	DVP_INFO("[DVP Ch%d] Wait stream done\n", dvp_vdev->ch);
	if (wait_for_completion_timeout(&dvp_vdev->finished, msecs_to_jiffies(200)) == 0)
		dev_warn(&dvp_vdev->vdev.dev, "Wait for stop streaming timeout!\n");
}

static void aic_dvp_stop_streaming(struct vb2_queue *vq)
{
	struct aic_dvp_vdev *dvp_vdev = vb2_get_drv_priv(vq);
	struct aic_dvp *dvp = dvp_vdev->dvp;
	u32 ch = dvp_vdev->ch;
	unsigned long flags;

	DVP_INFO("[DVP Ch%d] Stop stream\n", ch);
	aic_dvp_wait_streaming(dvp_vdev);

	aic_dvp_enable_int(dvp, ch, 0);
	aic_dvp_capture_stop(dvp, ch);
	aic_dvp_update_ctl(dvp, ch);

	/* Release all active buffers */
	spin_lock_irqsave(&dvp_vdev->qlock, flags);
	aic_dvp_return_all_buffers(dvp_vdev, VB2_BUF_STATE_ERROR);
	spin_unlock_irqrestore(&dvp_vdev->qlock, flags);

	mutex_lock(&dvp->lock);
	dvp->stream_cnt--;
	mutex_unlock(&dvp->lock);
	if (unlikely(dvp->stream_cnt < 0)) {
		dev_err(&dvp_vdev->vdev.dev, "Ch%d: Streaming count < 0\n", ch);
		return;
	}
	if (!dvp->stream_cnt)
		video_device_pipeline_stop(&dvp_vdev->vdev);
	v4l2_subdev_call(dvp->sensor_subdev, video, s_stream, 0);
}

static const struct vb2_ops aic_dvp_qops = {
	.queue_setup		= aic_dvp_queue_setup,
	.buf_prepare		= aic_dvp_buf_prepare,
	.buf_queue		= aic_dvp_buf_queue,
	.start_streaming	= aic_dvp_start_streaming,
	.stop_streaming		= aic_dvp_stop_streaming,
	.wait_prepare		= vb2_ops_wait_prepare,
	.wait_finish		= vb2_ops_wait_finish,
};

static int aic_dvp_ch_isr(struct aic_dvp *dvp, u32 ch, u32 sta)
{
	struct aic_dvp_vdev *dvp_vdev = dvp->dvp_vdev[ch];
	struct aic_dvp_stat *stat = &dvp_vdev->stat;
	struct device *dev = &dvp_vdev->vdev.dev;
	unsigned long flags;
	u32 err = 0;

	if (sta & DVP_IRQ_BUF_FULL) {
		DVP_INFO("[DVP Ch%d] Buf is full! %#x\n", ch, sta);
		stat->full++;
		aic_dvp_show_stat(dvp_vdev);
		err = 1;
	} else if (sta & DVP_IRQ_IN_VER_CHG) {
		DVP_INFO("[DVP Ch%d] Line number changed %#x\n", ch, sta);
		stat->ver_chg++;
		aic_dvp_show_stat(dvp_vdev);
	} else if (sta & DVP_IRQ_IN_HOR_CHG) {
		DVP_INFO("[DVP Ch%d] Line length changed %#x\n", ch, sta);
		stat->hor_chg++;
		aic_dvp_show_stat(dvp_vdev);
	} else if (sta & DVP_IRQ_XY_CODE_ERR) {
		DVP_INFO("[DVP Ch%d] XY code error %#x\n", ch, sta);
		stat->xy_code_err++;
		aic_dvp_clr_fifo(dvp);
		return -1;
	}

	if (sta & DVP_IRQ_FRAME_DONE) {
		if (err)
			aic_dvp_clr_fifo(dvp);

		if (V4L2_FIELD_IS_INTERLACED(dvp->cfg.field)) {
			/* If the first field is a bottom field, ignore it */
			if (!dvp_vdev->recv_first_top && aic_dvp_is_bottom_field(ch)) {
				DVP_INFO("[DVP Ch%d] The first field is bottom - ignored\n", ch);
				aic_dvp_clr_fifo(dvp);
				dvp_vdev->recv_first_top = true;
				return IRQ_HANDLED;
			}

			if (aic_dvp_is_top_field(ch)) {
				dvp_vdev->recv_first_top = true;
				return IRQ_HANDLED;
			}
		}

		spin_lock_irqsave(&dvp_vdev->qlock, flags);
		if (aic_dvp_frame_done(dvp, ch, err))
			dev_warn(dev, "Ch%d: Failed to complete buf\n", ch);
		spin_unlock_irqrestore(&dvp_vdev->qlock, flags);
		stat->done++;
	}

	if (sta & DVP_IRQ_HNUM) {
		if (V4L2_FIELD_IS_INTERLACED(dvp->cfg.field)) {
			aic_dvp_get_current_xy(dvp, ch);

			if (aic_dvp_is_top_field(ch)) {
				spin_lock_irqsave(&dvp_vdev->qlock, flags);
				aic_dvp_top_field_done(dvp, ch, err);
				spin_unlock_irqrestore(&dvp_vdev->qlock, flags);
				dvp_vdev->recv_first_top = true;
				stat->update++;
				return IRQ_HANDLED;
			}

			/* If the first field is a bottom field, ignore it */
			if (!dvp_vdev->recv_first_top) {
				DVP_INFO("[DVP Ch%d] The first field is bottom - ignore\n", ch);
				return IRQ_HANDLED;
			}
		}

		spin_lock_irqsave(&dvp_vdev->qlock, flags);
		if (aic_dvp_update_addr(dvp, ch))
			DVP_INFO("[DVP Ch%d] Failed to update buf. sta %#x\n", ch, sta);
		spin_unlock_irqrestore(&dvp_vdev->qlock, flags);
		stat->update++;
	}

	return 0;
}

irqreturn_t aic_dvp_isr(int irq, void *data)
{
	struct aic_dvp *dvp = data;
	u32 sta = 0;

	for (int i = 0; i < dvp->ch_num; i++) {
		if (!aic_dvp_is_enable(dvp, i))
			continue;

		sta = aic_dvp_clr_int(dvp, i);
		dev_dbg(dvp->dev, "IRQ status %#x, sequence %d\n",
			sta, dvp->dvp_vdev[i]->stat.sequence);
		if (sta)
			aic_dvp_ch_isr(dvp, i, sta);
	}

	return IRQ_HANDLED;
}

int aic_dvp_buf_register(struct aic_dvp *dvp, u32 ch)
{
	struct aic_dvp_vdev *dvp_vdev = dvp->dvp_vdev[ch];
	struct vb2_queue *q = &dvp_vdev->queue;
	int ret = 0, i;

	spin_lock_init(&dvp_vdev->qlock);
	mutex_init(&dvp_vdev->lock);
	init_completion(&dvp_vdev->finished);

	INIT_LIST_HEAD(&dvp_vdev->buf_list);
	for (i = 0; i < DVP_MAX_BUF; i++)
		dvp_vdev->vbuf[i] = NULL;

	q->min_buffers_needed = DVP_MIN_BUF;
	q->type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
	q->io_modes = VB2_MMAP;
	q->lock = &dvp_vdev->lock;
	q->drv_priv = dvp_vdev;
	q->buf_struct_size = sizeof(struct aic_dvp_buf);
	q->ops = &aic_dvp_qops;
	q->mem_ops = &vb2_dma_contig_memops;
	q->timestamp_flags = V4L2_BUF_FLAG_TIMESTAMP_MONOTONIC;
	q->dev = &dvp_vdev->vdev.dev;
	q->dma_attrs = DMA_ATTR_WRITE_COMBINE;
	q->dev->dma_coherent = false;

	ret = vb2_queue_init(q);
	if (ret < 0) {
		dev_err(&dvp_vdev->vdev.dev, "failed to initialize VB2 queue\n");
		goto err_free_mutex;
	}

	interlaced = dvp->cfg.field;
	return 0;

err_free_mutex:
	mutex_destroy(&dvp_vdev->lock);
	return ret;
}

void aic_dvp_buf_unregister(struct aic_dvp *dvp, u32 ch)
{
	struct aic_dvp_vdev *dvp_vdev = dvp->dvp_vdev[ch];

	vb2_queue_release(&dvp_vdev->queue);
	mutex_destroy(&dvp_vdev->lock);
}
