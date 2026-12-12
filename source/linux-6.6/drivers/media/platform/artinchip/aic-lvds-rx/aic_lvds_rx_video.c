// SPDX-License-Identifier: GPL-2.0-only
/*
 * Video device node for ArtInChip LVDS Rx
 *
 * Implements the V4L2 ioctls, file operations, and subdev pad ops
 * for the LVDS Rx capture device. Output is single-plane RGB888.
 *
 * Copyright (C) 2023-2026 ArtInChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#include <linux/device.h>
#include <linux/pm_runtime.h>
#include <linux/reset.h>
#include <linux/clk.h>
#include <linux/spinlock.h>

#include <media/v4l2-ioctl.h>
#include <media/v4l2-mc.h>
#include <media/videobuf2-v4l2.h>

#include "aic_lvds_rx.h"

#define LVDS_RX_DEFAULT_WIDTH	1024
#define LVDS_RX_DEFAULT_HEIGHT	600

/* Supported output formats: single-plane RGB888 / BGR888 */
static const struct {
	u32	pixelformat;
	enum lvds_rx_rgb_order	rgb_order;
	u32	bpp;
} aic_lvds_rx_out_fmt[] = {
	{
		.pixelformat = V4L2_PIX_FMT_RGB24,
		.rgb_order = LVDS_RX_ORDER_RGB,
		.bpp = 24
	},
	{
		.pixelformat = V4L2_PIX_FMT_BGR24,
		.rgb_order = LVDS_RX_ORDER_BGR,
		.bpp = 24
	},
};

/* Supported input mbus codes. Both byte orders are accepted and mean the same
 * thing to the controller -- the R/B distinction is carried by the output
 * format above.
 */
static const struct {
	u32 mbus;
	u32 bpp;
} aic_lvds_rx_in_fmt[] = {
	{
		.mbus = MEDIA_BUS_FMT_RGB888_1X24,
		.bpp = 24
	},
	{
		.mbus = MEDIA_BUS_FMT_BGR888_1X24,
		.bpp = 24
	},
};

/* ===========================================================================
 * Format helpers
 * =========================================================================== */

static int aic_lvds_rx_in_fmt_valid(u32 mbus)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(aic_lvds_rx_in_fmt); i++) {
		if (aic_lvds_rx_in_fmt[i].mbus == mbus)
			return aic_lvds_rx_in_fmt[i].bpp;
	}

	pr_warn("%s() - Invalid mbus: %#x\n", __func__, mbus);
	return -1;
}

static int aic_lvds_rx_out_fmt_valid(u32 pixelformat)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(aic_lvds_rx_out_fmt); i++) {
		if (aic_lvds_rx_out_fmt[i].pixelformat == pixelformat)
			return aic_lvds_rx_out_fmt[i].rgb_order;
	}

	return -1;
}

static void aic_lvds_rx_try_fmt(struct v4l2_pix_format_mplane *pix)
{
	if (aic_lvds_rx_out_fmt_valid(pix->pixelformat) < 0)
		pix->pixelformat = aic_lvds_rx_out_fmt[0].pixelformat;

	/* Clamp to supported range */
	pix->width = clamp(pix->width, 1U, LVDS_RX_MAX_WIDTH);
	pix->height = clamp(pix->height, 1U, LVDS_RX_MAX_HEIGHT);

	pix->field = V4L2_FIELD_NONE;
	pix->colorspace = V4L2_COLORSPACE_SRGB;
	pix->xfer_func = V4L2_MAP_XFER_FUNC_DEFAULT(pix->colorspace);
	pix->ycbcr_enc = V4L2_MAP_YCBCR_ENC_DEFAULT(pix->colorspace);
	pix->quantization = V4L2_MAP_QUANTIZATION_DEFAULT(true,
						pix->colorspace,
						pix->ycbcr_enc);
	pix->num_planes = 1;

	memset(pix->reserved, 0, sizeof(pix->reserved));

	/* Single-plane RGB888: stride = width * 3, size = stride * height */
	pix->plane_fmt[0].bytesperline = pix->width * 3;
	pix->plane_fmt[0].sizeimage = pix->plane_fmt[0].bytesperline *
				      pix->height;
	memset(pix->plane_fmt[0].reserved, 0,
	       sizeof(pix->plane_fmt[0].reserved));
	pix->plane_fmt[1].bytesperline = 0;
	pix->plane_fmt[1].sizeimage = 0;
}

/* ===========================================================================
 * V4L2 ioctl operations
 * =========================================================================== */

static int aic_lvds_rx_querycap(struct file *file, void *priv,
				struct v4l2_capability *cap)
{
	struct aic_lvds_rx_link *link = video_drvdata(file);

	strscpy(cap->driver, KBUILD_MODNAME, sizeof(cap->driver));
	strscpy(cap->card, LVDS_RX_NAME, sizeof(cap->card));
	snprintf(cap->bus_info, sizeof(cap->bus_info), "platform:%s",
		 dev_name(link->lvds->dev));

	return 0;
}

static int aic_lvds_rx_enum_input(struct file *file, void *priv,
				  struct v4l2_input *inp)
{
	if (inp->index != 0)
		return -EINVAL;

	inp->type = V4L2_INPUT_TYPE_CAMERA;
	strscpy(inp->name, "LVDS Rx", sizeof(inp->name));
	return 0;
}

static int aic_lvds_rx_g_input(struct file *file, void *fh,
			       unsigned int *i)
{
	*i = 0;
	return 0;
}

static int aic_lvds_rx_s_input(struct file *file, void *fh,
			       unsigned int i)
{
	if (i != 0)
		return -EINVAL;
	return 0;
}

static int aic_lvds_rx_enum_fmt_vid_cap(struct file *file, void *priv,
					struct v4l2_fmtdesc *f)
{
	if (f->index >= ARRAY_SIZE(aic_lvds_rx_out_fmt))
		return -EINVAL;

	f->pixelformat = aic_lvds_rx_out_fmt[f->index].pixelformat;
	return 0;
}

static int aic_lvds_rx_g_fmt_vid_cap(struct file *file, void *priv,
				     struct v4l2_format *f)
{
	struct aic_lvds_rx_link *link = video_drvdata(file);

	f->fmt.pix_mp = link->fmt;
	return 0;
}

static int aic_lvds_rx_try_fmt_vid_cap(struct file *file, void *priv,
				       struct v4l2_format *f)
{
	aic_lvds_rx_try_fmt(&f->fmt.pix_mp);
	return 0;
}

static int aic_lvds_rx_s_fmt_vid_cap(struct file *file, void *priv,
				     struct v4l2_format *f)
{
	struct aic_lvds_rx_link *link = video_drvdata(file);
	struct aic_lvds_rx *lvds = link->lvds;
	unsigned long flags;

	/* The link mutex (also queue/vdev lock) is held, so the state only
	 * needs to be read under the lock that stop_streaming() writes it
	 * under.
	 */
	spin_lock_irqsave(&link->qlock, flags);
	if (link->state != LVDS_RX_LINK_IDLE) {
		spin_unlock_irqrestore(&link->qlock, flags);
		return -EBUSY;
	}
	spin_unlock_irqrestore(&link->qlock, flags);

	aic_lvds_rx_try_fmt(&f->fmt.pix_mp);
	link->fmt = f->fmt.pix_mp;

	/* set_cfg() reads rgb_order under hw_lock, so take the same lock
	 * here to keep it consistent with the pixel format.
	 */
	spin_lock_irqsave(&lvds->hw_lock, flags);
	link->rgb_order = aic_lvds_rx_out_fmt_valid(link->fmt.pixelformat);
	spin_unlock_irqrestore(&lvds->hw_lock, flags);

	return 0;
}

static const struct v4l2_ioctl_ops aic_lvds_rx_ioctl_ops = {
	.vidioc_querycap		= aic_lvds_rx_querycap,

	.vidioc_enum_fmt_vid_cap	= aic_lvds_rx_enum_fmt_vid_cap,
	.vidioc_g_fmt_vid_cap_mplane	= aic_lvds_rx_g_fmt_vid_cap,
	.vidioc_s_fmt_vid_cap_mplane	= aic_lvds_rx_s_fmt_vid_cap,
	.vidioc_try_fmt_vid_cap_mplane	= aic_lvds_rx_try_fmt_vid_cap,

	.vidioc_enum_input		= aic_lvds_rx_enum_input,
	.vidioc_g_input			= aic_lvds_rx_g_input,
	.vidioc_s_input			= aic_lvds_rx_s_input,

	.vidioc_reqbufs			= vb2_ioctl_reqbufs,
	.vidioc_create_bufs		= vb2_ioctl_create_bufs,
	.vidioc_querybuf		= vb2_ioctl_querybuf,
	.vidioc_qbuf			= vb2_ioctl_qbuf,
	.vidioc_dqbuf			= vb2_ioctl_dqbuf,
	.vidioc_expbuf			= vb2_ioctl_expbuf,
	.vidioc_prepare_buf		= vb2_ioctl_prepare_buf,
	.vidioc_streamon		= vb2_ioctl_streamon,
	.vidioc_streamoff		= vb2_ioctl_streamoff,
};

/* ===========================================================================
 * File operations
 * =========================================================================== */

static int aic_lvds_rx_open(struct file *file)
{
	struct aic_lvds_rx_link *link = video_drvdata(file);
	struct aic_lvds_rx *lvds = link->lvds;
	int ret;

	ret = mutex_lock_interruptible(&link->lock);
	if (ret)
		return ret;

	if (!video_is_registered(&link->vdev)) {
		ret = -ENODEV;
		goto err_unlock;
	}

	ret = pm_runtime_resume_and_get(lvds->dev);
	if (ret < 0) {
		/* If the resume callback failed, later resumes return -EINVAL
		 * without running the callback.  pm_runtime_set_suspended()
		 * clears the saved error; it briefly disables runtime PM and
		 * enables it again, so do not call pm_runtime_enable() here.
		 */
		if (pm_runtime_set_suspended(lvds->dev))
			dev_dbg(lvds->dev, "set_suspended failed after resume error\n");
		goto err_unlock;
	}

	/* pm_runtime_resume_and_get() runs the resume callback, which calls
	 * hw_enable().  When runtime PM is already active, the callback does not
	 * run; call hw_enable() unconditionally to cover a failed system resume
	 * that left runtime_status active but the controller off.  hw_enable()
	 * returns early when the controller is on.
	 */
	ret = aic_lvds_rx_hw_enable(lvds);
	if (ret)
		goto err_pm_put;

	ret = v4l2_fh_open(file);
	if (ret)
		goto err_pm_put;

	mutex_unlock(&link->lock);
	return 0;

err_pm_put:
	pm_runtime_mark_last_busy(lvds->dev);
	pm_runtime_put_autosuspend(lvds->dev);
err_unlock:
	mutex_unlock(&link->lock);
	return ret;
}

static int aic_lvds_rx_release(struct file *file)
{
	struct aic_lvds_rx_link *link = video_drvdata(file);

	mutex_lock(&link->lock);
	_vb2_fop_release(file, NULL);
	pm_runtime_mark_last_busy(link->lvds->dev);
	pm_runtime_put_autosuspend(link->lvds->dev);
	mutex_unlock(&link->lock);
	return 0;
}

static const struct v4l2_file_operations aic_lvds_rx_fops = {
	.owner		= THIS_MODULE,
	.open		= aic_lvds_rx_open,
	.release	= aic_lvds_rx_release,
	.unlocked_ioctl	= video_ioctl2,
	.read		= vb2_fop_read,
	.write		= vb2_fop_write,
	.poll		= vb2_fop_poll,
	.mmap		= vb2_fop_mmap,
};

/* ===========================================================================
 * Subdev pad operations
 * =========================================================================== */

static const struct v4l2_mbus_framefmt aic_lvds_rx_pad_fmt_default = {
	.width = LVDS_RX_DEFAULT_WIDTH,
	.height = LVDS_RX_DEFAULT_HEIGHT,
	.code = MEDIA_BUS_FMT_RGB888_1X24,
	.field = V4L2_FIELD_NONE,
	.colorspace = V4L2_COLORSPACE_SRGB,
	.ycbcr_enc = V4L2_YCBCR_ENC_DEFAULT,
	.quantization = V4L2_QUANTIZATION_DEFAULT,
	.xfer_func = V4L2_XFER_FUNC_DEFAULT,
};

static int aic_lvds_rx_subdev_init_cfg(struct v4l2_subdev *subdev,
				       struct v4l2_subdev_state *state)
{
	struct v4l2_mbus_framefmt *fmt;

	fmt = v4l2_subdev_get_try_format(subdev, state, LVDS_RX_SUBDEV_SINK);
	*fmt = aic_lvds_rx_pad_fmt_default;

	fmt = v4l2_subdev_get_try_format(subdev, state, LVDS_RX_SUBDEV_SOURCE);
	*fmt = aic_lvds_rx_pad_fmt_default;

	return 0;
}

static int aic_lvds_rx_subdev_get_fmt(struct v4l2_subdev *subdev,
				      struct v4l2_subdev_state *sta,
				      struct v4l2_subdev_format *fmt)
{
	struct aic_lvds_rx_link *link = container_of(subdev, struct aic_lvds_rx_link,
						 subdev);
	struct v4l2_mbus_framefmt *subdev_fmt;
	unsigned long flags;

	if (fmt->which == V4L2_SUBDEV_FORMAT_TRY) {
		subdev_fmt = v4l2_subdev_get_try_format(subdev, sta, fmt->pad);
		fmt->format = *subdev_fmt;
		return 0;
	}

	/* The core takes no subdev state lock unless the driver allocated an
	 * active state, so the read must take the lock set_fmt() writes under.
	 */
	spin_lock_irqsave(&link->qlock, flags);
	fmt->format = link->subdev_fmt;
	spin_unlock_irqrestore(&link->qlock, flags);

	return 0;
}

static int aic_lvds_rx_subdev_set_fmt(struct v4l2_subdev *subdev,
				      struct v4l2_subdev_state *sta,
				      struct v4l2_subdev_format *fmt)
{
	struct aic_lvds_rx_link *link = container_of(subdev, struct aic_lvds_rx_link,
						 subdev);
	struct v4l2_mbus_framefmt *subdev_fmt, *source_fmt;
	unsigned long flags;
	bool active = fmt->which == V4L2_SUBDEV_FORMAT_ACTIVE;
	int ret = 0;

	/* The subdev path does not hold the queue mutex, so take the link
	 * mutex to serialise the check with start/stop.
	 */
	if (active) {
		mutex_lock(&link->lock);
		spin_lock_irqsave(&link->qlock, flags);
		if (link->state != LVDS_RX_LINK_IDLE)
			ret = -EBUSY;
		spin_unlock_irqrestore(&link->qlock, flags);
		if (ret)
			goto out_unlock;
	}

	if (aic_lvds_rx_in_fmt_valid(fmt->format.code) < 0) {
		ret = -EINVAL;
		goto out_unlock;
	}

	/* Clamp size */
	fmt->format.width = clamp(fmt->format.width, 1U, LVDS_RX_MAX_WIDTH);
	fmt->format.height = clamp(fmt->format.height, 1U, LVDS_RX_MAX_HEIGHT);
	fmt->format.field = V4L2_FIELD_NONE;
	fmt->format.colorspace = V4L2_COLORSPACE_SRGB;

	if (fmt->which == V4L2_SUBDEV_FORMAT_TRY) {
		/* TRY keeps one format per pad, so the source must be copied. */
		subdev_fmt = v4l2_subdev_get_try_format(subdev, sta,
							LVDS_RX_SUBDEV_SINK);
		source_fmt = v4l2_subdev_get_try_format(subdev, sta,
							LVDS_RX_SUBDEV_SOURCE);
		*subdev_fmt = fmt->format;
		*source_fmt = fmt->format;
	} else {
		/* get_fmt() reads subdev_fmt under the same lock. */
		spin_lock_irqsave(&link->qlock, flags);
		link->subdev_fmt = fmt->format;
		spin_unlock_irqrestore(&link->qlock, flags);
	}

out_unlock:
	if (active)
		mutex_unlock(&link->lock);
	return ret;
}

static int aic_lvds_rx_subdev_enum_mbus_code(struct v4l2_subdev *subdev,
					     struct v4l2_subdev_state *state,
					     struct v4l2_subdev_mbus_code_enum *mbus)
{
	if (mbus->index >= ARRAY_SIZE(aic_lvds_rx_in_fmt))
		return -EINVAL;

	mbus->code = aic_lvds_rx_in_fmt[mbus->index].mbus;
	return 0;
}

static const struct v4l2_subdev_pad_ops aic_lvds_rx_subdev_pad_ops = {
	.link_validate	= v4l2_subdev_link_validate_default,
	.init_cfg	= aic_lvds_rx_subdev_init_cfg,
	.get_fmt	= aic_lvds_rx_subdev_get_fmt,
	.set_fmt	= aic_lvds_rx_subdev_set_fmt,
	.enum_mbus_code	= aic_lvds_rx_subdev_enum_mbus_code,
};

const struct v4l2_subdev_ops aic_lvds_rx_subdev_ops = {
	.pad = &aic_lvds_rx_subdev_pad_ops,
};

/* ===========================================================================
 * Video device registration
 * =========================================================================== */

int aic_lvds_rx_video_register(struct aic_lvds_rx *lvds, u32 video_idx, u32 ch)
{
	struct aic_lvds_rx_link *link = &lvds->link[ch];
	struct video_device *vdev = &link->vdev;
	int ret;

	vdev->device_caps = V4L2_CAP_VIDEO_CAPTURE_MPLANE | V4L2_CAP_STREAMING;
	vdev->v4l2_dev = &lvds->v4l2;
	vdev->queue = &link->queue;
	snprintf(vdev->name, sizeof(vdev->name), "%s%u", LVDS_RX_NAME,
		 video_idx);
	vdev->release = video_device_release_empty;
	vdev->lock = &link->lock;
	vdev->fops = &aic_lvds_rx_fops;
	vdev->ioctl_ops = &aic_lvds_rx_ioctl_ops;
	video_set_drvdata(vdev, link);

	/* Set default format */
	link->fmt.pixelformat = aic_lvds_rx_out_fmt[0].pixelformat;
	link->fmt.width = LVDS_RX_DEFAULT_WIDTH;
	link->fmt.height = LVDS_RX_DEFAULT_HEIGHT;
	aic_lvds_rx_try_fmt(&link->fmt);
	link->rgb_order = aic_lvds_rx_out_fmt_valid(link->fmt.pixelformat);
	link->subdev_fmt = aic_lvds_rx_pad_fmt_default;

	ret = video_register_device(vdev, VFL_TYPE_VIDEO, -1);
	if (ret) {
		dev_err(lvds->dev,
			"video%u (ch%u): failed to register video node: %d\n",
			video_idx, ch, ret);
		return ret;
	}

	dev_info(lvds->dev, "Device registered as %s\n",
		 video_device_node_name(vdev));
	return 0;
}
