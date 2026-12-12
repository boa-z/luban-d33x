// SPDX-License-Identifier: GPL-2.0-only
/*
 * The video-device part of ArtInChip DVP controller driver.
 *
 * Copyright (C) 2020-2025 ArtInChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#include <linux/device.h>
#include <linux/pm_runtime.h>
#include <linux/reset.h>
#include <linux/clk.h>

#include <media/v4l2-ioctl.h>
#include <media/v4l2-mc.h>
#include <media/videobuf2-v4l2.h>

#include "aic_dvp.h"

#define DVP_DEFAULT_WIDTH	640
#define DVP_DEFAULT_HEIGHT	480

static const struct {
	u32 mbus;
	enum dvp_input fmt;
	enum dvp_input_yuv_seq yuv_seq;
} aic_dvp_in_fmt[] = {
	{MEDIA_BUS_FMT_YUYV8_2X8,     DVP_IN_YUV422, DVP_YUV_DATA_SEQ_YUYV},
	{MEDIA_BUS_FMT_YVYU8_2X8,     DVP_IN_YUV422, DVP_YUV_DATA_SEQ_YVYU},
	{MEDIA_BUS_FMT_UYVY8_2X8,     DVP_IN_YUV422, DVP_YUV_DATA_SEQ_UYVY},
	{MEDIA_BUS_FMT_UYVY8_1X16,    DVP_IN_YUV422, DVP_YUV_DATA_SEQ_UYVY},
	{MEDIA_BUS_FMT_VYUY8_2X8,     DVP_IN_YUV422, DVP_YUV_DATA_SEQ_VYUY},
	{MEDIA_BUS_FMT_RGB565_2X8_LE, DVP_IN_RAW,    0},
	{MEDIA_BUS_FMT_SGBRG8_1X8,    DVP_IN_RAW,    0},
	{MEDIA_BUS_FMT_RGB888_1X24,   DVP_IN_RGB888, 0},
};

static const struct {
	u32 pixelformat;
	enum dvp_output fmt;
	u32 bpp;
} aic_dvp_out_fmt[] = {
	{V4L2_PIX_FMT_GREY,   DVP_OUT_RAW_PASSTHROUGH,       8},
	{V4L2_PIX_FMT_RGB565, DVP_OUT_RAW_PASSTHROUGH,      16},
	{V4L2_PIX_FMT_RGB24,  DVP_OUT_RAW_PASSTHROUGH,      24},
	{V4L2_PIX_FMT_NV16,   DVP_OUT_YUV422_COMBINED_NV16, 16},
	{V4L2_PIX_FMT_NV12,   DVP_OUT_YUV420_COMBINED_NV12, 12},
	// TODO: Add RAW_PASSTHROUGH
};

static int aic_dvp_out_fmt_valid(u32 pixelformat)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(aic_dvp_out_fmt); i++) {
		if (aic_dvp_out_fmt[i].pixelformat == pixelformat)
			return aic_dvp_out_fmt[i].fmt;
	}
	pr_err("%s() - Invalid pixelformat: %#x\n", __func__, pixelformat);
	return -1;
}

static int aic_dvp_in_fmt_valid(struct aic_dvp_config *cfg, u32 mbus)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(aic_dvp_in_fmt); i++) {
		if (aic_dvp_in_fmt[i].mbus == mbus) {
			/* Can not change BT656/BT1120 in runtime */
			if (cfg->input != DVP_IN_BT656 && cfg->input != DVP_IN_BT1120_16)
				cfg->input = aic_dvp_in_fmt[i].fmt;
			cfg->input_seq = aic_dvp_in_fmt[i].yuv_seq;
			return 0;
		}
	}

	pr_err("%s() - Invalid mbus: %#x\n", __func__, mbus);
	return -1;
}

int aic_dvp_fmt_to_bpp(u32 pixelformat, enum dvp_output ofmt)
{
	for (int i = 0; i < ARRAY_SIZE(aic_dvp_out_fmt); i++) {
		if ((aic_dvp_out_fmt[i].pixelformat == pixelformat) &&
			(aic_dvp_out_fmt[i].fmt == ofmt))
			return aic_dvp_out_fmt[i].bpp;
	}

	pr_err("%s() - Invalid output format: %#x - %#x\n",
		__func__, pixelformat, ofmt);
	return 0;
}

static void aic_dvp_fmt_to_size(u32 pixelformat, enum dvp_output ofmt,
			 u32 width, u32 height,
			 u32 *y_stride, u32 *y_size,
			 u32 *uv_stride, u32 *uv_size)
{
	*uv_stride = 16;
	*uv_size   = 64;

	if (ofmt == DVP_OUT_RAW_PASSTHROUGH) {
		*y_stride = ALIGN(width, 8) * aic_dvp_fmt_to_bpp(pixelformat, ofmt) / 8;
		*y_size = *y_stride * height;
		return;
	}

	/* NV12 & NV16 */
	*y_stride = ALIGN(width, 16);
	*y_size = *y_stride * ALIGN(height, 16);
	*uv_stride = *y_stride;
	if (ofmt == DVP_OUT_YUV420_COMBINED_NV12)
		*uv_size = *y_size >> 1;
	else
		*uv_size = *y_size;
}

static int aic_dvp_querycap(struct file *file, void *priv,
			    struct v4l2_capability *cap)
{
	struct aic_dvp_vdev *dvp_vdev = video_drvdata(file);

	strscpy(cap->driver, KBUILD_MODNAME, sizeof(cap->driver));
	strscpy(cap->card, AIC_DVP_NAME, sizeof(cap->card));
	snprintf(cap->bus_info, sizeof(cap->bus_info), "platform:%s",
		 dev_name(&dvp_vdev->vdev.dev));

	return 0;
}

static int aic_dvp_enum_input(struct file *file, void *priv,
			      struct v4l2_input *inp)
{
	if (inp->index != 0)
		return -EINVAL;

	inp->type = V4L2_INPUT_TYPE_CAMERA;
	strscpy(inp->name, "Camera", sizeof(inp->name));

	return 0;
}

static int aic_dvp_g_input(struct file *file, void *fh,
			   unsigned int *i)
{
	*i = 0;

	return 0;
}

static int aic_dvp_s_input(struct file *file, void *fh,
			   unsigned int i)
{
	if (i != 0)
		return -EINVAL;

	return 0;
}

static void _aic_dvp_try_fmt(struct aic_dvp *dvp,
			     struct v4l2_pix_format_mplane *pix)
{
	int ofmt = 0;
	int num_planes = 2;

	ofmt = aic_dvp_out_fmt_valid(pix->pixelformat);
	if (ofmt < 0) {
		pix->pixelformat = aic_dvp_out_fmt[0].pixelformat;
		ofmt = aic_dvp_out_fmt[0].fmt;
	}

	if (pix->pixelformat == V4L2_PIX_FMT_RGB24 ||
	    pix->pixelformat == V4L2_PIX_FMT_BGR24 ||
	    pix->pixelformat == V4L2_PIX_FMT_RGB565) {
		num_planes = 1;
	}

	pix->field = V4L2_FIELD_NONE;
	pix->colorspace = V4L2_COLORSPACE_SRGB;
	pix->xfer_func = V4L2_MAP_XFER_FUNC_DEFAULT(pix->colorspace);
	pix->ycbcr_enc = V4L2_MAP_YCBCR_ENC_DEFAULT(pix->colorspace);
	pix->quantization = V4L2_MAP_QUANTIZATION_DEFAULT(true, pix->colorspace, pix->ycbcr_enc);
	pix->num_planes = num_planes;

	memset(pix->reserved, 0, sizeof(pix->reserved));

	aic_dvp_fmt_to_size(pix->pixelformat, ofmt, pix->width, pix->height,
			    &pix->plane_fmt[0].bytesperline,
			    &pix->plane_fmt[0].sizeimage,
			    &pix->plane_fmt[1].bytesperline,
			    &pix->plane_fmt[1].sizeimage);

	if (num_planes == 1) {
		pix->plane_fmt[1].bytesperline = 0;
		pix->plane_fmt[1].sizeimage = 0;
	}
}

static int aic_dvp_try_fmt_vid_cap(struct file *file, void *priv,
				   struct v4l2_format *f)
{
	struct aic_dvp_vdev *dvp_vdev = video_drvdata(file);
	struct aic_dvp *dvp = dvp_vdev->dvp;

	_aic_dvp_try_fmt(dvp, &f->fmt.pix_mp);

	return 0;
}

static int aic_dvp_s_fmt_vid_cap(struct file *file, void *priv,
				 struct v4l2_format *f)
{
	struct aic_dvp_vdev *dvp_vdev = video_drvdata(file);
	struct aic_dvp *dvp = dvp_vdev->dvp;
	int i;

	_aic_dvp_try_fmt(dvp, &f->fmt.pix_mp);
	dvp->fmt = f->fmt.pix_mp;

	/* Save the configuration for DVP controller */
	dvp->cfg.output = aic_dvp_out_fmt_valid(dvp->fmt.pixelformat);
	dvp->cfg.width = dvp->fmt.width;
	dvp->cfg.height = dvp->fmt.height;
	for (i = 0; i < DVP_MAX_PLANE; i++) {
		dvp->cfg.stride[i] = dvp->fmt.plane_fmt[i].bytesperline;
		dvp->cfg.sizeimage[i] = dvp->fmt.plane_fmt[i].sizeimage;
	}

	return 0;
}

static int aic_dvp_g_fmt_vid_cap(struct file *file, void *priv,
				 struct v4l2_format *f)
{
	struct aic_dvp_vdev *dvp_vdev = video_drvdata(file);
	struct aic_dvp *dvp = dvp_vdev->dvp;

	f->fmt.pix_mp = dvp->fmt;
	return 0;
}

static int aic_dvp_enum_fmt_vid_cap(struct file *file, void *priv,
				    struct v4l2_fmtdesc *f)
{
	if (f->index >= ARRAY_SIZE(aic_dvp_out_fmt))
		return -EINVAL;

	f->pixelformat = aic_dvp_out_fmt[f->index].pixelformat;

	return 0;
}

static const struct v4l2_ioctl_ops aic_dvp_ioctl_ops = {
	.vidioc_querycap		= aic_dvp_querycap,

	.vidioc_enum_fmt_vid_cap	= aic_dvp_enum_fmt_vid_cap,
	.vidioc_g_fmt_vid_cap_mplane	= aic_dvp_g_fmt_vid_cap,
	.vidioc_s_fmt_vid_cap_mplane	= aic_dvp_s_fmt_vid_cap,
	.vidioc_try_fmt_vid_cap_mplane	= aic_dvp_try_fmt_vid_cap,

	.vidioc_enum_input		= aic_dvp_enum_input,
	.vidioc_g_input			= aic_dvp_g_input,
	.vidioc_s_input			= aic_dvp_s_input,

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

static int aic_dvp_open(struct file *file)
{
	struct aic_dvp_vdev *dvp_vdev = video_drvdata(file);
	struct aic_dvp *dvp = dvp_vdev->dvp;
	int ret;

	ret = mutex_lock_interruptible(&dvp_vdev->lock);
	if (ret)
		return ret;

	ret = pm_runtime_get_sync(dvp->dev);
	if (ret < 0)
		goto err_pm_put;

	ret = v4l2_pipeline_pm_get(&dvp_vdev->vdev.entity);
	if (ret)
		goto err_pm_put;

	ret = v4l2_fh_open(file);
	if (ret)
		goto err_pipeline_pm_put;

	if (!dvp->ref_cnt) {
		clk_set_rate(dvp->clk, dvp->clk_rate);
		clk_prepare_enable(dvp->clk);
		reset_control_deassert(dvp->rst);
		aic_dvp_enable(dvp, 1);
	}
	dvp->ref_cnt++;

	mutex_unlock(&dvp_vdev->lock);
	return 0;

err_pipeline_pm_put:
	v4l2_pipeline_pm_put(&dvp_vdev->vdev.entity);

err_pm_put:
	pm_runtime_put(dvp->dev);
	mutex_unlock(&dvp_vdev->lock);

	return ret;
}

static int aic_dvp_release(struct file *file)
{
	struct aic_dvp_vdev *dvp_vdev = video_drvdata(file);
	struct aic_dvp *dvp = dvp_vdev->dvp;

	mutex_lock(&dvp_vdev->lock);

	dvp->ref_cnt--;
	if (!dvp->ref_cnt) {
		if (dvp_vdev->streaming)
			aic_dvp_wait_streaming(dvp_vdev);

		aic_dvp_enable(dvp, 0);
		reset_control_assert(dvp->rst);
		clk_disable_unprepare(dvp->clk);
	}

	_vb2_fop_release(file, NULL);
	v4l2_pipeline_pm_put(&dvp_vdev->vdev.entity);
	pm_runtime_put(dvp->dev);

	mutex_unlock(&dvp_vdev->lock);
	return 0;
}

static const struct v4l2_file_operations aic_dvp_fops = {
	.owner		= THIS_MODULE,
	.open		= aic_dvp_open,
	.release	= aic_dvp_release,
	.unlocked_ioctl	= video_ioctl2,
	.read		= vb2_fop_read,
	.write		= vb2_fop_write,
	.poll		= vb2_fop_poll,
	.mmap		= vb2_fop_mmap,
};

static const struct v4l2_mbus_framefmt aic_dvp_pad_fmt_default = {
	.width = DVP_DEFAULT_WIDTH,
	.height = DVP_DEFAULT_HEIGHT,
	.code = MEDIA_BUS_FMT_YUYV8_2X8,
	.field = V4L2_FIELD_NONE,
	.colorspace = V4L2_COLORSPACE_RAW,
	.ycbcr_enc = V4L2_YCBCR_ENC_DEFAULT,
	.quantization = V4L2_QUANTIZATION_DEFAULT,
	.xfer_func = V4L2_XFER_FUNC_DEFAULT,
};

static int aic_dvp_subdev_init_cfg(struct v4l2_subdev *subdev,
				   struct v4l2_subdev_state *state)
{
	struct v4l2_mbus_framefmt *fmt;

	fmt = v4l2_subdev_get_try_format(subdev, state, DVP_SUBDEV_SINK);
	*fmt = aic_dvp_pad_fmt_default;

	return 0;
}

static int aic_dvp_subdev_get_fmt(struct v4l2_subdev *subdev,
				  struct v4l2_subdev_state *sta,
				  struct v4l2_subdev_format *fmt)
{
	struct aic_dvp *dvp = container_of(subdev, struct aic_dvp, subdev);
	struct v4l2_mbus_framefmt *subdev_fmt;

	if (fmt->which == V4L2_SUBDEV_FORMAT_TRY)
		subdev_fmt = v4l2_subdev_get_try_format(subdev, sta, fmt->pad);
	else
		subdev_fmt = &dvp->subdev_fmt;

	fmt->format = *subdev_fmt;
	return 0;
}

static int aic_dvp_subdev_set_fmt(struct v4l2_subdev *subdev,
				  struct v4l2_subdev_state *sta,
				  struct v4l2_subdev_format *fmt)
{
	struct aic_dvp *dvp = container_of(subdev, struct aic_dvp, subdev);
	struct v4l2_mbus_framefmt *subdev_fmt;

	if (fmt->which == V4L2_SUBDEV_FORMAT_TRY)
		subdev_fmt = v4l2_subdev_get_try_format(subdev, sta, fmt->pad);
	else
		subdev_fmt = &dvp->subdev_fmt;

	/* We can only set the format on the sink pad */
	if (fmt->pad == DVP_SUBDEV_SINK) {
		if (aic_dvp_in_fmt_valid(&dvp->cfg, fmt->format.code) < 0)
			return -EINVAL;

		/* It's the sink, only allow changing the frame size */
		subdev_fmt->width = fmt->format.width;
		subdev_fmt->height = fmt->format.height;
		subdev_fmt->code = fmt->format.code;
	}

	fmt->format = *subdev_fmt;

	return 0;
}

static int
aic_dvp_subdev_enum_mbus_code(struct v4l2_subdev *subdev,
			      struct v4l2_subdev_state *state,
			      struct v4l2_subdev_mbus_code_enum *mbus)
{
	if (mbus->index >= ARRAY_SIZE(aic_dvp_in_fmt))
		return -EINVAL;

	mbus->code = aic_dvp_in_fmt[mbus->index].mbus;

	return 0;
}

static const struct v4l2_subdev_pad_ops aic_dvp_subdev_pad_ops = {
	.link_validate	= v4l2_subdev_link_validate_default,
	.init_cfg	= aic_dvp_subdev_init_cfg,
	.get_fmt	= aic_dvp_subdev_get_fmt,
	.set_fmt	= aic_dvp_subdev_set_fmt,
	.enum_mbus_code	= aic_dvp_subdev_enum_mbus_code,
};

const struct v4l2_subdev_ops aic_dvp_subdev_ops = {
	.pad = &aic_dvp_subdev_pad_ops,
};

int aic_dvp_video_register(struct aic_dvp *dvp, u32 ch)
{
	struct aic_dvp_vdev *dvp_vdev = dvp->dvp_vdev[ch];
	struct video_device *vdev = &dvp_vdev->vdev;
	int ret;

	vdev->device_caps = V4L2_CAP_VIDEO_CAPTURE_MPLANE | V4L2_CAP_STREAMING;
	vdev->v4l2_dev = &dvp->v4l2;
	vdev->queue = &dvp_vdev->queue;
	snprintf(vdev->name, 32, "%s%d", KBUILD_MODNAME, ch);
	vdev->release = video_device_release_empty;
	vdev->lock = &dvp_vdev->lock;

	/* Set a default format */
	dvp->fmt.pixelformat = aic_dvp_out_fmt[0].pixelformat;
	dvp->fmt.width = DVP_DEFAULT_WIDTH;
	dvp->fmt.height = DVP_DEFAULT_HEIGHT;
	_aic_dvp_try_fmt(dvp, &dvp->fmt);
	dvp->subdev_fmt = aic_dvp_pad_fmt_default;

	vdev->fops = &aic_dvp_fops;
	vdev->ioctl_ops = &aic_dvp_ioctl_ops;
	video_set_drvdata(vdev, dvp_vdev);

	ret = video_register_device(&dvp_vdev->vdev, VFL_TYPE_VIDEO, -1);
	if (ret)
		return ret;

	ret = dma_set_coherent_mask(&dvp_vdev->vdev.dev, DMA_BIT_MASK(32));
	if (ret) {
		video_unregister_device(&dvp_vdev->vdev);
		return ret;
	}

	dev_info(&vdev->dev, "Device registered as %s\n",
		 video_device_node_name(vdev));

	return 0;
}
