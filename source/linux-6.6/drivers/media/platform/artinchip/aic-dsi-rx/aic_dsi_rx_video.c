// SPDX-License-Identifier: GPL-2.0-only
/*
 * The video-device part of ArtInChip DSI Rx controller driver.
 *
 * Copyright (C) 2020-2025 ArtInChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#include <linux/device.h>
#include <linux/pm_runtime.h>
#include <linux/reset.h>
#include <linux/clk.h>

#include <media/mipi-csi2.h>
#include <media/v4l2-ioctl.h>
#include <media/v4l2-mc.h>
#include <media/videobuf2-v4l2.h>

#include "aic_dsi_rx.h"

#define DSI_DEFAULT_WIDTH	1280
#define DSI_DEFAULT_HEIGHT	720

static const struct {
	u32 mbus;
	enum dsi_input_fmt input_fmt;
	u32 bpp;
} aic_dsi_in_fmt[] = {
	{MEDIA_BUS_FMT_VYUY8_1_5X8, DSI_IN_FMT_YUV420, 12},
	{MEDIA_BUS_FMT_UYVY8_1_5X8, DSI_IN_FMT_YUV420, 12},
	{MEDIA_BUS_FMT_UYVY8_1X16,  DSI_IN_FMT_YUV422, 16},

	{MEDIA_BUS_FMT_RGB565_1X16,        DSI_IN_FMT_RGB565,   16},
	{MEDIA_BUS_FMT_RGB666_1X18,        DSI_IN_FMT_RGB666,   18},
	{MEDIA_BUS_FMT_RGB666_1X24_CPADHI, DSI_IN_FMT_RGB666LS, 24},
	{MEDIA_BUS_FMT_RGB888_1X24,        DSI_IN_FMT_RGB888,   24},
};

#define MEDIA_BUS_FMT_RGB666_1X18		0x1009
#define MEDIA_BUS_FMT_BGR666_1X18		0x1023

static const struct {
	u32 pixelformat;
	enum dsi_output_fmt output_fmt;
} aic_dsi_out_fmt[] = {
	{0xff,                DSI_OUT_INVALID},
	{V4L2_PIX_FMT_RGB565, DSI_OUT_RGB565},
	{V4L2_PIX_FMT_BGR666, DSI_OUT_RGB666},
	{V4L2_PIX_FMT_BGR24,  DSI_OUT_RGB888},
	{V4L2_PIX_FMT_NV12,   DSI_OUT_NV12_NV16},
	{V4L2_PIX_FMT_NV16,   DSI_OUT_NV12_NV16},
	{V4L2_PIX_FMT_NV21,   DSI_OUT_NV21_NV61},
	{V4L2_PIX_FMT_NV61,   DSI_OUT_NV21_NV61},
};

static int aic_dsi_out_fmt_valid(u32 pixelformat)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(aic_dsi_out_fmt); i++) {
		if (aic_dsi_out_fmt[i].pixelformat == pixelformat)
			return aic_dsi_out_fmt[i].output_fmt;
	}
	pr_debug("%s() - pixelformat: %#x\n", __func__, pixelformat);
	return aic_dsi_out_fmt[0].output_fmt;
}

static int aic_dsi_in_fmt_valid(u32 mbus)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(aic_dsi_in_fmt); i++) {
		if (aic_dsi_in_fmt[i].mbus == mbus)
			return aic_dsi_in_fmt[i].input_fmt;
	}

	pr_warn("%s() - Invalid mbus: %#x\n", __func__, mbus);
	return -1;
}

int aic_dsi_fmt_to_bpp(enum dsi_input_fmt fmt)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(aic_dsi_in_fmt); i++) {
		if (aic_dsi_in_fmt[i].input_fmt == fmt)
			return aic_dsi_in_fmt[i].bpp;
	}

	pr_warn("%s() - Invalid input format: %#x\n", __func__, fmt);
	return 16;
}

static void aic_dsi_fmt_to_size(enum dsi_input_fmt ifmt,
				enum dsi_output_fmt ofmt,
				u32 w, u32 h,
				u32 *y_stride, u32 *y_size,
				u32 *uv_stride, u32 *uv_size)
{
	int bpp = 0;

	if (ifmt >= DSI_IN_FMT_YUV422) {
		/* For YUV format */
		*y_stride  = ALIGN(w, 8);
		*y_size    = *y_stride * h;
		*uv_stride = *y_stride;
		if (ifmt == DSI_IN_FMT_YUV420)
			*uv_size = *y_size / 2;
		else
			*uv_size = *y_size;
	} else {
		/* For RGB format */
		bpp = aic_dsi_fmt_to_bpp(ifmt);
		*y_stride  = ALIGN(w, 8) * bpp / 8;
		*y_size    = *y_stride * h;
		*uv_stride = 16;
		*uv_size   = 64;
	}
}

static int aic_dsi_querycap(struct file *file, void *priv,
			    struct v4l2_capability *cap)
{
	struct aic_dsi_vdev *dsi_vdev = video_drvdata(file);
	struct aic_dsi *dsi = dsi_vdev->dsi;

	strscpy(cap->driver, KBUILD_MODNAME, sizeof(cap->driver));
	strscpy(cap->card, AIC_DSI_NAME, sizeof(cap->card));
	snprintf(cap->bus_info, sizeof(cap->bus_info), "platform:%s",
		 dev_name(dsi->dev));

	return 0;
}

static int aic_dsi_enum_input(struct file *file, void *priv,
			      struct v4l2_input *inp)
{
	if (inp->index != 0)
		return -EINVAL;

	inp->type = V4L2_INPUT_TYPE_CAMERA;
	strscpy(inp->name, "Camera", sizeof(inp->name));

	return 0;
}

static int aic_dsi_g_input(struct file *file, void *fh, unsigned int *i)
{
	*i = 0;

	return 0;
}

static int aic_dsi_s_input(struct file *file, void *fh, unsigned int i)
{
	if (i != 0)
		return -EINVAL;

	return 0;
}

static void _aic_dsi_try_fmt(struct aic_dsi *dsi, struct v4l2_pix_format_mplane *pix)
{
	int ofmt = 0;

	ofmt = aic_dsi_out_fmt_valid(pix->pixelformat);
	if (ofmt < 0) {
		pix->pixelformat = aic_dsi_out_fmt[0].pixelformat;
		ofmt = DSI_OUT_NV12_NV16;
	}

	pix->field = V4L2_FIELD_NONE;
	pix->colorspace = V4L2_COLORSPACE_SRGB;
	pix->xfer_func = V4L2_MAP_XFER_FUNC_DEFAULT(pix->colorspace);
	pix->ycbcr_enc = V4L2_MAP_YCBCR_ENC_DEFAULT(pix->colorspace);
	pix->quantization = V4L2_MAP_QUANTIZATION_DEFAULT(true,
				pix->colorspace, pix->ycbcr_enc);
	pix->num_planes = DSI_MAX_PLANE;

	memset(pix->reserved, 0, sizeof(pix->reserved));

	aic_dsi_fmt_to_size(dsi->cfg.input_fmt, ofmt,
			    pix->width + dsi->cfg.hmargin,
			    pix->height + dsi->cfg.vmargin,
			    &pix->plane_fmt[0].bytesperline,
			    &pix->plane_fmt[0].sizeimage,
			    &pix->plane_fmt[1].bytesperline,
			    &pix->plane_fmt[1].sizeimage);
}

static int aic_dsi_try_fmt_vid_cap(struct file *file, void *priv,
				   struct v4l2_format *f)
{
	struct aic_dsi_vdev *dsi_vdev = video_drvdata(file);
	struct aic_dsi *dsi = dsi_vdev->dsi;

	_aic_dsi_try_fmt(dsi, &f->fmt.pix_mp);

	return 0;
}

static int aic_dsi_s_fmt_vid_cap(struct file *file, void *priv,
				 struct v4l2_format *f)
{
	struct aic_dsi_vdev *dsi_vdev = video_drvdata(file);
	struct aic_dsi *dsi = dsi_vdev->dsi;
	int i;

	_aic_dsi_try_fmt(dsi, &f->fmt.pix_mp);
	dsi->fmt = f->fmt.pix_mp;

	/* Save the configuration for DSI controller */
	dsi->cfg.output_fmt = aic_dsi_out_fmt_valid(dsi->fmt.pixelformat);
	dsi->cfg.width = dsi->fmt.width;
	dsi->cfg.height = dsi->fmt.height;
	for (i = 0; i < DSI_MAX_PLANE; i++) {
		dsi->cfg.stride[i] = dsi->fmt.plane_fmt[i].bytesperline;
		dsi->cfg.sizeimage[i] = dsi->fmt.plane_fmt[i].sizeimage;
	}

	return 0;
}

static int aic_dsi_g_fmt_vid_cap(struct file *file, void *priv,
				 struct v4l2_format *f)
{
	struct aic_dsi_vdev *dsi_vdev = video_drvdata(file);
	struct aic_dsi *dsi = dsi_vdev->dsi;

	f->fmt.pix_mp = dsi->fmt;

	return 0;
}

static int aic_dsi_enum_fmt_vid_cap(struct file *file, void *priv,
				    struct v4l2_fmtdesc *f)
{
	if (f->index >= ARRAY_SIZE(aic_dsi_out_fmt))
		return -EINVAL;

	f->pixelformat = aic_dsi_out_fmt[f->index].pixelformat;

	return 0;
}

static const struct v4l2_ioctl_ops aic_dsi_ioctl_ops = {
	.vidioc_querycap		= aic_dsi_querycap,

	.vidioc_enum_fmt_vid_cap	= aic_dsi_enum_fmt_vid_cap,
	.vidioc_g_fmt_vid_cap_mplane	= aic_dsi_g_fmt_vid_cap,
	.vidioc_s_fmt_vid_cap_mplane	= aic_dsi_s_fmt_vid_cap,
	.vidioc_try_fmt_vid_cap_mplane	= aic_dsi_try_fmt_vid_cap,

	.vidioc_enum_input		= aic_dsi_enum_input,
	.vidioc_g_input			= aic_dsi_g_input,
	.vidioc_s_input			= aic_dsi_s_input,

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

static int aic_dsi_open(struct file *file)
{
	struct aic_dsi_vdev *dsi_vdev = video_drvdata(file);
	struct aic_dsi *dsi = dsi_vdev->dsi;
	int ret;

	ret = mutex_lock_interruptible(&dsi_vdev->lock);
	if (ret)
		return ret;

	ret = pm_runtime_get_sync(dsi->dev);
	if (ret < 0)
		goto err_unlock;

	ret = v4l2_pipeline_pm_get(&dsi_vdev->vdev.entity);
	if (ret)
		goto err_pm_put;

	ret = v4l2_fh_open(file);
	if (ret)
		goto err_pipeline_pm_put;

	if (!dsi->ref_cnt) {
		clk_prepare_enable(dsi->clk);
		reset_control_deassert(dsi->rst);
		aic_dsi_wb_qos_set(dsi);
		aic_dsi_enable(dsi, 1);
	}
	dsi->ref_cnt++;

	mutex_unlock(&dsi_vdev->lock);
	return 0;

err_pipeline_pm_put:
	v4l2_pipeline_pm_put(&dsi_vdev->vdev.entity);

err_pm_put:
	pm_runtime_put(dsi->dev);

err_unlock:
	mutex_unlock(&dsi_vdev->lock);

	return ret;
}

static int aic_dsi_release(struct file *file)
{
	struct aic_dsi_vdev *dsi_vdev = video_drvdata(file);
	struct aic_dsi *dsi = dsi_vdev->dsi;

	mutex_lock(&dsi_vdev->lock);

	dsi->ref_cnt--;
	if (!dsi->ref_cnt) {
		if (READ_ONCE(dsi_vdev->streaming))
			aic_dsi_wait_streaming(dsi_vdev);

		aic_dsi_enable(dsi, 0);
		reset_control_assert(dsi->rst);
		clk_disable_unprepare(dsi->clk);
	}

	_vb2_fop_release(file, NULL);
	v4l2_pipeline_pm_put(&dsi_vdev->vdev.entity);
	pm_runtime_put(dsi->dev);

	mutex_unlock(&dsi_vdev->lock);
	return 0;
}

static const struct v4l2_file_operations aic_dsi_fops = {
	.owner		= THIS_MODULE,
	.open		= aic_dsi_open,
	.release	= aic_dsi_release,
	.unlocked_ioctl	= video_ioctl2,
	.read		= vb2_fop_read,
	.write		= vb2_fop_write,
	.poll		= vb2_fop_poll,
	.mmap		= vb2_fop_mmap,
};

static const struct v4l2_mbus_framefmt aic_dsi_pad_fmt_default = {
	.width = DSI_DEFAULT_WIDTH,
	.height = DSI_DEFAULT_HEIGHT,
	.code = MEDIA_BUS_FMT_Y10_1X10,
	.field = V4L2_FIELD_NONE,
	.colorspace = V4L2_COLORSPACE_RAW,
	.ycbcr_enc = V4L2_YCBCR_ENC_DEFAULT,
	.quantization = V4L2_QUANTIZATION_DEFAULT,
	.xfer_func = V4L2_XFER_FUNC_DEFAULT,
};

static int aic_dsi_subdev_init_cfg(struct v4l2_subdev *subdev,
				   struct v4l2_subdev_state *state)
{
	struct v4l2_mbus_framefmt *fmt;

	fmt = v4l2_subdev_get_try_format(subdev, state, DSI_SUBDEV_SINK);
	*fmt = aic_dsi_pad_fmt_default;

	return 0;
}

static int aic_dsi_subdev_get_fmt(struct v4l2_subdev *subdev,
				  struct v4l2_subdev_state *sta,
				  struct v4l2_subdev_format *fmt)
{
	struct aic_dsi *dsi = container_of(subdev, struct aic_dsi, subdev);
	struct v4l2_mbus_framefmt *subdev_fmt;

	if (fmt->which == V4L2_SUBDEV_FORMAT_TRY)
		subdev_fmt = v4l2_subdev_get_try_format(subdev, sta, fmt->pad);
	else
		subdev_fmt = &dsi->subdev_fmt;

	fmt->format = *subdev_fmt;
	return 0;
}

static int aic_dsi_subdev_set_fmt(struct v4l2_subdev *subdev,
				  struct v4l2_subdev_state *sta,
				  struct v4l2_subdev_format *fmt)
{
	struct aic_dsi *dsi = container_of(subdev, struct aic_dsi, subdev);
	struct v4l2_mbus_framefmt *subdev_fmt;

	if (fmt->which == V4L2_SUBDEV_FORMAT_TRY)
		subdev_fmt = v4l2_subdev_get_try_format(subdev, sta, fmt->pad);
	else
		subdev_fmt = &dsi->subdev_fmt;

	/* We can only set the format on the sink pad */
	if (fmt->pad == DSI_SUBDEV_SINK) {
		if (aic_dsi_in_fmt_valid(fmt->format.code) < 0)
			return -EINVAL;

		/* It's the sink, only allow changing the frame size */
		subdev_fmt->width = fmt->format.width;
		subdev_fmt->height = fmt->format.height;
		subdev_fmt->code = fmt->format.code;

		dsi->cfg.input_fmt = aic_dsi_in_fmt_valid(fmt->format.code);
	}

	fmt->format = *subdev_fmt;

	return 0;
}

static int
aic_dsi_subdev_enum_mbus_code(struct v4l2_subdev *subdev,
			      struct v4l2_subdev_state *state,
			      struct v4l2_subdev_mbus_code_enum *mbus)
{
	if (mbus->index >= ARRAY_SIZE(aic_dsi_in_fmt))
		return -EINVAL;

	mbus->code = aic_dsi_in_fmt[mbus->index].mbus;

	return 0;
}

static const struct v4l2_subdev_pad_ops aic_dsi_subdev_pad_ops = {
	.link_validate	= v4l2_subdev_link_validate_default,
	.init_cfg	= aic_dsi_subdev_init_cfg,
	.get_fmt	= aic_dsi_subdev_get_fmt,
	.set_fmt	= aic_dsi_subdev_set_fmt,
	.enum_mbus_code	= aic_dsi_subdev_enum_mbus_code,
};

const struct v4l2_subdev_ops aic_dsi_subdev_ops = {
	.pad = &aic_dsi_subdev_pad_ops,
};

int aic_dsi_video_register(struct aic_dsi *dsi)
{
	struct aic_dsi_vdev *dsi_vdev = dsi->dsi_vdev;
	struct video_device *vdev = &dsi_vdev->vdev;
	int ret;

	vdev->device_caps = V4L2_CAP_VIDEO_CAPTURE_MPLANE | V4L2_CAP_STREAMING;
	vdev->v4l2_dev = &dsi->v4l2;
	vdev->queue = &dsi_vdev->queue;
	strscpy(vdev->name, KBUILD_MODNAME, sizeof(vdev->name));
	vdev->release = video_device_release_empty;
	vdev->lock = &dsi_vdev->lock;

	/* Set a default format, prefer the DT-described input timing */
	dsi->fmt.pixelformat = aic_dsi_out_fmt[0].pixelformat;
	dsi->fmt.width = dsi->cfg.def_width ? dsi->cfg.def_width : DSI_DEFAULT_WIDTH;
	dsi->fmt.height = dsi->cfg.def_height ? dsi->cfg.def_height : DSI_DEFAULT_HEIGHT;
	dsi->subdev_fmt = aic_dsi_pad_fmt_default;
	if (dsi->cfg.def_mbus_code)
		dsi->subdev_fmt.code = dsi->cfg.def_mbus_code;
	dsi->subdev_fmt.width = dsi->fmt.width;
	dsi->subdev_fmt.height = dsi->fmt.height;
	dsi->cfg.input_fmt = aic_dsi_in_fmt_valid(dsi->subdev_fmt.code);
	_aic_dsi_try_fmt(dsi, &dsi->fmt);

	vdev->fops = &aic_dsi_fops;
	vdev->ioctl_ops = &aic_dsi_ioctl_ops;
	video_set_drvdata(vdev, dsi_vdev);

	ret = video_register_device(&dsi_vdev->vdev, VFL_TYPE_VIDEO, -1);
	if (ret)
		return ret;

	ret = dma_set_coherent_mask(&dsi_vdev->vdev.dev, DMA_BIT_MASK(32));
	if (ret) {
		video_unregister_device(&dsi_vdev->vdev);
		return ret;
	}

	dev_info(&vdev->dev, "Device registered as %s\n",
		 video_device_node_name(vdev));

	return 0;
}
