// SPDX-License-Identifier: GPL-2.0-only
/*
 * The video-device part of ArtInChip CSI controller driver.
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

#include "aic_csi.h"

#define CSI_DEFAULT_WIDTH	1280
#define CSI_DEFAULT_HEIGHT	720

static const struct {
	u32 mbus;
	enum csi_input_fmt input_fmt;
	u32 bpp;
} aic_csi_in_fmt[] = {
	{MEDIA_BUS_FMT_VYUY8_1_5X8, MIPI_CSI2_DT_YUV420_8B,  12},
	{MEDIA_BUS_FMT_UYVY8_1_5X8, MIPI_CSI2_DT_YUV420_8B,  12},
	// {MEDIA_BUS_FMT_UYVY8_2X8, MIPI_CSI2_DT_YUV420_10B, 13}, // Linux unsupported?
	{MEDIA_BUS_FMT_UYVY8_1X16,  MIPI_CSI2_DT_YUV422_8B,  16},
	{MEDIA_BUS_FMT_UYVY10_1X20, MIPI_CSI2_DT_YUV422_10B, 20},

	{MEDIA_BUS_FMT_RGB565_1X16, MIPI_CSI2_DT_RGB565, 16},
	{MEDIA_BUS_FMT_RBG888_1X24, MIPI_CSI2_DT_RGB888, 24},
	{MEDIA_BUS_FMT_BGR888_1X24, MIPI_CSI2_DT_RGB888, 24},

	{MEDIA_BUS_FMT_SGBRG8_1X8,  MIPI_CSI2_DT_RAW8,  8},
	{MEDIA_BUS_FMT_Y8_1X8,      MIPI_CSI2_DT_RAW8,  8},
	{MEDIA_BUS_FMT_Y10_1X10,    MIPI_CSI2_DT_RAW10, 10},
};

static const struct {
	u32 pixelformat;
	enum csi_output_fmt output_fmt;
} aic_csi_out_fmt[] = {
	{0xff,              CSI_OUT_RAW},
	{V4L2_PIX_FMT_NV12, CSI_OUT_NV12_NV16},
	{V4L2_PIX_FMT_NV16, CSI_OUT_NV12_NV16},
	{V4L2_PIX_FMT_NV21, CSI_OUT_NV21_NV61},
	{V4L2_PIX_FMT_NV61, CSI_OUT_NV21_NV61},
};

static int aic_csi_out_fmt_valid(u32 pixelformat)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(aic_csi_out_fmt); i++) {
		if (aic_csi_out_fmt[i].pixelformat == pixelformat)
			return aic_csi_out_fmt[i].output_fmt;
	}
	pr_info("%s() - pixelformat: %#x\n", __func__, pixelformat);
	return aic_csi_out_fmt[0].output_fmt;
}

static int aic_csi_in_fmt_valid(u32 mbus)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(aic_csi_in_fmt); i++) {
		if (aic_csi_in_fmt[i].mbus == mbus)
			return aic_csi_in_fmt[i].input_fmt;
	}

	pr_warn("%s() - Invalid mbus: %#x\n", __func__, mbus);
	return -1;
}

int aic_csi_fmt_to_bpp(enum csi_input_fmt fmt)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(aic_csi_in_fmt); i++) {
		if (aic_csi_in_fmt[i].input_fmt == fmt)
			return aic_csi_in_fmt[i].bpp;
	}

	pr_warn("%s() - Invalid input format: %#x\n", __func__, fmt);
	return 16;
}

static void aic_csi_fmt_to_size(enum csi_input_fmt ifmt,
				enum csi_output_fmt ofmt,
				u32 w, u32 h,
				u32 *y_stride, u32 *y_size,
				u32 *uv_stride, u32 *uv_size)
{
	int bpp = 0;

	if (ifmt == CSI_IN_FMT_YUV420_8 || ifmt == CSI_IN_FMT_YUV422_8) {
		*y_stride  = ALIGN(w, 8);
		*y_size    = *y_stride * h;
		*uv_stride = *y_stride;
		*uv_size   = *uv_stride * h;
		if (ifmt == CSI_IN_FMT_YUV420_8)
			*uv_size /= 2;
		return;
	}

	if (ifmt == CSI_IN_FMT_YUV420_10 || ifmt == CSI_IN_FMT_YUV422_10) {
		*y_stride  = ALIGN(w * 2, 8);
		*y_size    = *y_stride * h;
		*uv_stride = *y_stride;
		*uv_size   = *y_size;
		if (ifmt == CSI_IN_FMT_YUV420_10)
			*uv_size /= 2;
		return;
	}

	bpp = aic_csi_fmt_to_bpp(ifmt);
	*y_stride  = ALIGN(w, 8) * bpp / 8;
	*y_size    = *y_stride * h;
	*uv_stride = 16;
	*uv_size   = 64;
}

static int aic_csi_querycap(struct file *file, void *priv,
			    struct v4l2_capability *cap)
{
	struct aic_csi_vdev *csi_vdev = video_drvdata(file);
	struct aic_csi *csi = csi_vdev->csi;

	strscpy(cap->driver, KBUILD_MODNAME, sizeof(cap->driver));
	strscpy(cap->card, AIC_CSI_NAME, sizeof(cap->card));
	snprintf(cap->bus_info, sizeof(cap->bus_info), "platform:%s",
		 dev_name(csi->dev));

	return 0;
}

static int aic_csi_enum_input(struct file *file, void *priv,
			      struct v4l2_input *inp)
{
	if (inp->index != 0)
		return -EINVAL;

	inp->type = V4L2_INPUT_TYPE_CAMERA;
	strscpy(inp->name, "Camera", sizeof(inp->name));

	return 0;
}

static int aic_csi_g_input(struct file *file, void *fh, unsigned int *i)
{
	*i = 0;

	return 0;
}

static int aic_csi_s_input(struct file *file, void *fh, unsigned int i)
{
	if (i != 0)
		return -EINVAL;

	return 0;
}

static void _aic_csi_try_fmt(struct aic_csi *csi, struct v4l2_pix_format_mplane *pix)
{
	int ofmt = 0;

	ofmt = aic_csi_out_fmt_valid(pix->pixelformat);
	if (ofmt < 0) {
		pix->pixelformat = aic_csi_out_fmt[0].pixelformat;
		ofmt = CSI_OUT_NV12_NV16;
	}

	pix->field = V4L2_FIELD_NONE;
	pix->colorspace = V4L2_COLORSPACE_SRGB;
	pix->xfer_func = V4L2_MAP_XFER_FUNC_DEFAULT(pix->colorspace);
	pix->ycbcr_enc = V4L2_MAP_YCBCR_ENC_DEFAULT(pix->colorspace);
	pix->quantization = V4L2_MAP_QUANTIZATION_DEFAULT(true,
				pix->colorspace, pix->ycbcr_enc);
	pix->num_planes = CSI_MAX_PLANE;

	memset(pix->reserved, 0, sizeof(pix->reserved));

	aic_csi_fmt_to_size(csi->cfg.input_fmt, ofmt,
			    pix->width,
			    pix->height,
			    &pix->plane_fmt[0].bytesperline,
			    &pix->plane_fmt[0].sizeimage,
			    &pix->plane_fmt[1].bytesperline,
			    &pix->plane_fmt[1].sizeimage);
}

static int aic_csi_try_fmt_vid_cap(struct file *file, void *priv,
				   struct v4l2_format *f)
{
	struct aic_csi_vdev *csi_vdev = video_drvdata(file);
	struct aic_csi *csi = csi_vdev->csi;

	_aic_csi_try_fmt(csi, &f->fmt.pix_mp);

	return 0;
}

static int aic_csi_s_fmt_vid_cap(struct file *file, void *priv,
				 struct v4l2_format *f)
{
	struct aic_csi_vdev *csi_vdev = video_drvdata(file);
	struct aic_csi *csi = csi_vdev->csi;
	int i;

	_aic_csi_try_fmt(csi, &f->fmt.pix_mp);
	csi->fmt = f->fmt.pix_mp;

	/* Save the configuration for CSI controller */
	csi->cfg.output_fmt = aic_csi_out_fmt_valid(csi->fmt.pixelformat);
	csi->cfg.width = csi->fmt.width;
	csi->cfg.height = csi->fmt.height;
	for (i = 0; i < CSI_MAX_PLANE; i++) {
		csi->cfg.stride[i] = csi->fmt.plane_fmt[i].bytesperline;
		csi->cfg.sizeimage[i] = csi->fmt.plane_fmt[i].sizeimage;
	}

	return 0;
}

static int aic_csi_g_fmt_vid_cap(struct file *file, void *priv,
				 struct v4l2_format *f)
{
	struct aic_csi_vdev *csi_vdev = video_drvdata(file);
	struct aic_csi *csi = csi_vdev->csi;

	f->fmt.pix_mp = csi->fmt;

	return 0;
}

static int aic_csi_enum_fmt_vid_cap(struct file *file, void *priv,
				    struct v4l2_fmtdesc *f)
{
	if (f->index >= ARRAY_SIZE(aic_csi_out_fmt))
		return -EINVAL;

	f->pixelformat = aic_csi_out_fmt[f->index].pixelformat;

	return 0;
}

static const struct v4l2_ioctl_ops aic_csi_ioctl_ops = {
	.vidioc_querycap		= aic_csi_querycap,

	.vidioc_enum_fmt_vid_cap	= aic_csi_enum_fmt_vid_cap,
	.vidioc_g_fmt_vid_cap_mplane	= aic_csi_g_fmt_vid_cap,
	.vidioc_s_fmt_vid_cap_mplane	= aic_csi_s_fmt_vid_cap,
	.vidioc_try_fmt_vid_cap_mplane	= aic_csi_try_fmt_vid_cap,

	.vidioc_enum_input		= aic_csi_enum_input,
	.vidioc_g_input			= aic_csi_g_input,
	.vidioc_s_input			= aic_csi_s_input,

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

static int aic_csi_open(struct file *file)
{
	struct aic_csi_vdev *csi_vdev = video_drvdata(file);
	struct aic_csi *csi = csi_vdev->csi;
	int ret;

	ret = mutex_lock_interruptible(&csi_vdev->lock);
	if (ret)
		return ret;

	ret = pm_runtime_get_sync(csi->dev);
	if (ret < 0)
		goto err_unlock;

	ret = v4l2_pipeline_pm_get(&csi_vdev->vdev.entity);
	if (ret)
		goto err_pm_put;

	ret = v4l2_fh_open(file);
	if (ret)
		goto err_pipeline_pm_put;

	if (!csi->ref_cnt) {
		clk_prepare_enable(csi->clk);
		reset_control_deassert(csi->rst);
		aic_csi_reset(csi);
		aic_csi_enable(csi, 1);
	}
	csi->ref_cnt++;

	mutex_unlock(&csi_vdev->lock);
	return 0;

err_pipeline_pm_put:
	v4l2_pipeline_pm_put(&csi_vdev->vdev.entity);

err_pm_put:
	pm_runtime_put(csi->dev);

err_unlock:
	mutex_unlock(&csi_vdev->lock);

	return ret;
}

static int aic_csi_release(struct file *file)
{
	struct aic_csi_vdev *csi_vdev = video_drvdata(file);
	struct aic_csi *csi = csi_vdev->csi;

	mutex_lock(&csi_vdev->lock);

	csi->ref_cnt--;
	if (!csi->ref_cnt) {
		if (READ_ONCE(csi_vdev->streaming))
			aic_csi_wait_streaming(csi_vdev);

		aic_csi_enable(csi, 0);
		reset_control_assert(csi->rst);
		clk_disable_unprepare(csi->clk);
	}

	_vb2_fop_release(file, NULL);
	v4l2_pipeline_pm_put(&csi_vdev->vdev.entity);
	pm_runtime_put(csi->dev);

	mutex_unlock(&csi_vdev->lock);
	return 0;
}

static const struct v4l2_file_operations aic_csi_fops = {
	.owner		= THIS_MODULE,
	.open		= aic_csi_open,
	.release	= aic_csi_release,
	.unlocked_ioctl	= video_ioctl2,
	.read		= vb2_fop_read,
	.write		= vb2_fop_write,
	.poll		= vb2_fop_poll,
	.mmap		= vb2_fop_mmap,
};

static const struct v4l2_mbus_framefmt aic_csi_pad_fmt_default = {
	.width = CSI_DEFAULT_WIDTH,
	.height = CSI_DEFAULT_HEIGHT,
	.code = MEDIA_BUS_FMT_Y10_1X10,
	.field = V4L2_FIELD_NONE,
	.colorspace = V4L2_COLORSPACE_RAW,
	.ycbcr_enc = V4L2_YCBCR_ENC_DEFAULT,
	.quantization = V4L2_QUANTIZATION_DEFAULT,
	.xfer_func = V4L2_XFER_FUNC_DEFAULT,
};

static int aic_csi_subdev_init_cfg(struct v4l2_subdev *subdev,
				   struct v4l2_subdev_state *state)
{
	struct v4l2_mbus_framefmt *fmt;

	fmt = v4l2_subdev_get_try_format(subdev, state, CSI_SUBDEV_SINK);
	*fmt = aic_csi_pad_fmt_default;

	return 0;
}

static int aic_csi_subdev_get_fmt(struct v4l2_subdev *subdev,
				  struct v4l2_subdev_state *sta,
				  struct v4l2_subdev_format *fmt)
{
	struct aic_csi *csi = container_of(subdev, struct aic_csi, subdev);
	struct v4l2_mbus_framefmt *subdev_fmt;

	if (fmt->which == V4L2_SUBDEV_FORMAT_TRY)
		subdev_fmt = v4l2_subdev_get_try_format(subdev, sta, fmt->pad);
	else
		subdev_fmt = &csi->subdev_fmt;

	fmt->format = *subdev_fmt;
	return 0;
}

static int aic_csi_subdev_set_fmt(struct v4l2_subdev *subdev,
				  struct v4l2_subdev_state *sta,
				  struct v4l2_subdev_format *fmt)
{
	struct aic_csi *csi = container_of(subdev, struct aic_csi, subdev);
	struct v4l2_mbus_framefmt *subdev_fmt;

	if (fmt->which == V4L2_SUBDEV_FORMAT_TRY)
		subdev_fmt = v4l2_subdev_get_try_format(subdev, sta, fmt->pad);
	else
		subdev_fmt = &csi->subdev_fmt;

	/* We can only set the format on the sink pad */
	if (fmt->pad == CSI_SUBDEV_SINK) {
		if (aic_csi_in_fmt_valid(fmt->format.code) < 0)
			return -EINVAL;

		/* It's the sink, only allow changing the frame size */
		subdev_fmt->width = fmt->format.width;
		subdev_fmt->height = fmt->format.height;
		subdev_fmt->code = fmt->format.code;

		csi->cfg.input_fmt = aic_csi_in_fmt_valid(fmt->format.code);
	}

	fmt->format = *subdev_fmt;

	return 0;
}

static int
aic_csi_subdev_enum_mbus_code(struct v4l2_subdev *subdev,
			      struct v4l2_subdev_state *state,
			      struct v4l2_subdev_mbus_code_enum *mbus)
{
	if (mbus->index >= ARRAY_SIZE(aic_csi_in_fmt))
		return -EINVAL;

	mbus->code = aic_csi_in_fmt[mbus->index].mbus;

	return 0;
}

static const struct v4l2_subdev_pad_ops aic_csi_subdev_pad_ops = {
	.link_validate	= v4l2_subdev_link_validate_default,
	.init_cfg	= aic_csi_subdev_init_cfg,
	.get_fmt	= aic_csi_subdev_get_fmt,
	.set_fmt	= aic_csi_subdev_set_fmt,
	.enum_mbus_code	= aic_csi_subdev_enum_mbus_code,
};

const struct v4l2_subdev_ops aic_csi_subdev_ops = {
	.pad = &aic_csi_subdev_pad_ops,
};

int aic_csi_video_register(struct aic_csi *csi, u32 ch)
{
	struct aic_csi_vdev *csi_vdev = csi->csi_vdev[ch];
	struct video_device *vdev = &csi_vdev->vdev;
	int ret;

	vdev->device_caps = V4L2_CAP_VIDEO_CAPTURE_MPLANE | V4L2_CAP_STREAMING;
	vdev->v4l2_dev = &csi->v4l2;
	vdev->queue = &csi_vdev->queue;
	strscpy(vdev->name, KBUILD_MODNAME, sizeof(vdev->name));
	vdev->release = video_device_release_empty;
	vdev->lock = &csi_vdev->lock;

	/* Set a default format */
	csi->fmt.pixelformat = aic_csi_out_fmt[0].pixelformat;
	csi->fmt.width = CSI_DEFAULT_WIDTH;
	csi->fmt.height = CSI_DEFAULT_HEIGHT;
	csi->subdev_fmt = aic_csi_pad_fmt_default;
	csi->cfg.input_fmt = aic_csi_in_fmt_valid(aic_csi_pad_fmt_default.code);
	_aic_csi_try_fmt(csi, &csi->fmt);

	vdev->fops = &aic_csi_fops;
	vdev->ioctl_ops = &aic_csi_ioctl_ops;
	video_set_drvdata(vdev, csi_vdev);

	ret = video_register_device(&csi_vdev->vdev, VFL_TYPE_VIDEO, -1);
	if (ret)
		return ret;

	ret = dma_set_coherent_mask(&csi_vdev->vdev.dev, DMA_BIT_MASK(32));
	if (ret) {
		video_unregister_device(&csi_vdev->vdev);
		return ret;
	}

	dev_info(&vdev->dev, "Device registered as %s\n",
		 video_device_node_name(vdev));

	return 0;
}
