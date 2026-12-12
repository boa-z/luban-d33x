// SPDX-License-Identifier: GPL-2.0-only
/*
 * The driver of ArtInChip DIT controller.
 *
 * Copyright (C) 2025 ArtInChip Technology Co., Ltd.
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#include <linux/clk.h>
#include <linux/clk-provider.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/pm_runtime.h>
#include <linux/reset.h>

#include <media/v4l2-device.h>
#include <media/v4l2-ioctl.h>
#include <media/v4l2-mem2mem.h>

#include "aic_dit.h"

struct dit_pix_fmt {
	u32 pix_fmt;
	enum dit_io_fmt dit_fmt;
};

static int motion_count;
module_param(motion_count, int, 0444);
MODULE_PARM_DESC(motion_count, "The number of motion pixel in previous frame");
static bool debug;
module_param(debug, bool, 0644);
MODULE_PARM_DESC(debug, "Show more debug log");

static const struct dit_pix_fmt aic_dit_src_fmt[] = {
	{V4L2_PIX_FMT_YUV420M, DIT_FMT_YUV420P},
	{V4L2_PIX_FMT_NV12,    DIT_FMT_NV12},
	{V4L2_PIX_FMT_NV21,    DIT_FMT_NV21},
	{V4L2_PIX_FMT_YUV422P, DIT_FMT_YUV422P},
	{V4L2_PIX_FMT_NV16,    DIT_FMT_NV16},
	{V4L2_PIX_FMT_NV61,    DIT_FMT_NV61},
	{0, 0}
};

static const struct dit_pix_fmt aic_dit_dst_fmt[] = {
	{V4L2_PIX_FMT_NV12,    DIT_FMT_NV12},
	{V4L2_PIX_FMT_NV21,    DIT_FMT_NV21},
	{V4L2_PIX_FMT_NV16,    DIT_FMT_NV16},
	{V4L2_PIX_FMT_NV61,    DIT_FMT_NV61},
	{0, 0}
};

static bool aic_dit_fmt_match(struct v4l2_pix_format_mplane *src,
			      struct v4l2_pix_format_mplane *dst)
{
	if (src->pixelformat == V4L2_PIX_FMT_YUV420M) {
		if ((dst->pixelformat == V4L2_PIX_FMT_NV12)
			| (dst->pixelformat == V4L2_PIX_FMT_NV21))
			return true;
		else
			return false;
	}

	if (src->pixelformat == V4L2_PIX_FMT_YUV422P) {
		if ((dst->pixelformat == V4L2_PIX_FMT_NV16)
			| (dst->pixelformat == V4L2_PIX_FMT_NV61))
			return true;
		else
			return false;
	}

	return true;
}

static bool aic_dit_is_planar(u32 fmt)
{
	if ((fmt == V4L2_PIX_FMT_YUV420M) | (fmt == V4L2_PIX_FMT_YUV422P))
		return true;
	else
		return false;
}

static void aic_dit_device_run(void *priv)
{
	struct vb2_v4l2_buffer *src = NULL, *dst = NULL;
	dma_addr_t buf0 = 0, buf1 = 0, buf2 = 0;
	struct aic_dit_ctx *ctx = priv;
	struct aic_dit_dev *dit = ctx->dit;

	src = v4l2_m2m_next_src_buf(ctx->fh.m2m_ctx);
	dst = v4l2_m2m_next_dst_buf(ctx->fh.m2m_ctx);

	v4l2_m2m_buf_copy_metadata(src, dst, true);

	if (ctx->prev)
		dit_mot_det_enable(dit, true);

	dit_size_set(dit, ctx->src_pixfmt.width, ctx->src_pixfmt.height);

	buf0 = vb2_dma_contig_plane_dma_addr(&src->vb2_buf, 0);
	buf1 = vb2_dma_contig_plane_dma_addr(&src->vb2_buf, 1);
	if (aic_dit_is_planar(ctx->src_pixfmt.pixelformat))
		buf2 = vb2_dma_contig_plane_dma_addr(&src->vb2_buf, 2);
	dit_in_buf_set(dit, buf0, buf1, buf2);
	dit_in_stride_set(dit, ctx->src_pixfmt.plane_fmt[0].bytesperline,
			  ctx->src_pixfmt.plane_fmt[1].bytesperline);

	if (ctx->prev) {
		buf0 = vb2_dma_contig_plane_dma_addr(&ctx->prev->vb2_buf, 0);
		buf1 = vb2_dma_contig_plane_dma_addr(&ctx->prev->vb2_buf, 1);
		if (aic_dit_is_planar(ctx->src_pixfmt.pixelformat))
			buf2 = vb2_dma_contig_plane_dma_addr(&ctx->prev->vb2_buf, 2);

		dit_pre_buf_set(dit, buf0, buf1, buf2);
	}

	buf0 = vb2_dma_contig_plane_dma_addr(&dst->vb2_buf, 0);
	buf1 = vb2_dma_contig_plane_dma_addr(&dst->vb2_buf, 1);
	dit_out_buf_set(dit, buf0, buf1);
	dit_out_stride_set(dit, ctx->dst_pixfmt.plane_fmt[0].bytesperline,
			   ctx->dst_pixfmt.plane_fmt[1].bytesperline);

	if (ctx->sequence & 0x1)
		dit_flag_buf_set(dit, ctx->flag0_buf_dma, ctx->flag1_buf_dma);
	else
		dit_flag_buf_set(dit, ctx->flag1_buf_dma, ctx->flag0_buf_dma);

	dit_fmt_set(dit, ctx->src_fmt, ctx->dst_fmt);

	ctx->sequence++;
	motion_count = 0;
	v4l2_printk(KERN_DEBUG, &dit->v4l2_dev, "%d. Start\n", ctx->sequence);
	dit_start(dit);
}

static void aic_dit_m2m_job_abort(void *priv)
{
	struct aic_dit_ctx *ctx = priv;

	/* Will cancel the transaction in the next interrupt handler */
	ctx->aborting = true;
}

static irqreturn_t aic_dit_isr(int irq, void *data)
{
	enum vb2_buffer_state state = VB2_BUF_STATE_DONE;
	struct vb2_v4l2_buffer *src = NULL, *dst = NULL;
	struct aic_dit_ctx *ctx = NULL;
	struct aic_dit_dev *dit = data;
	unsigned int val = 0;

	ctx = v4l2_m2m_get_curr_priv(dit->m2m_dev);
	if (!ctx) {
		v4l2_err(&dit->v4l2_dev,
			 "Instance released before the end of transaction\n");
		return IRQ_NONE;
	}

	val = dit_int_clr(dit);
	v4l2_printk(KERN_DEBUG, &dit->v4l2_dev, "ISR %#x\n", val);
	if (val & DIT_INT_ERR)
		state = VB2_BUF_STATE_ERROR;

	if (!(val & DIT_INT_FRAME_FINISH)) {
		if (state == VB2_BUF_STATE_ERROR) {
			v4l2_printk(KERN_DEBUG, &dit->v4l2_dev, "Force reset\n");
			dit_reset(dit);
		}
		return IRQ_HANDLED;
	}

	dst = v4l2_m2m_dst_buf_remove(ctx->fh.m2m_ctx);
	v4l2_m2m_buf_done(dst, state);

	src = v4l2_m2m_src_buf_remove(ctx->fh.m2m_ctx);
	if (ctx->prev)
		v4l2_m2m_buf_done(ctx->prev, state);
	ctx->prev = src;

	v4l2_m2m_job_finish(ctx->dit->m2m_dev, ctx->fh.m2m_ctx);
	motion_count = dit_mot_cnt_get(dit);

	if (debug) {
		val = dit_cycle_get(dit);
		v4l2_printk(KERN_INFO, &dit->v4l2_dev, "Time %d us(%#x)\n",
			    val / (dit->clk_rate / 1000000), val);
	}
	return IRQ_HANDLED;
}

static int aic_dit_clk_enable(struct aic_dit_dev *dit, bool enable)
{
	int ret = 0;

	if (!enable) {
		if (!clk_hw_is_enabled(__clk_get_hw(dit->clk)))
			return 0;

		ret = reset_control_assert(dit->rst);
		clk_disable_unprepare(dit->clk);
		clk_rate_exclusive_put(dit->clk);
		return ret;
	}

	if (clk_hw_is_enabled(__clk_get_hw(dit->clk)))
		return 0;

	ret = clk_set_rate_exclusive(dit->clk, dit->clk_rate);
	if (ret) {
		dev_err(dit->dev, "Failed to set exclusive mod clock rate\n");
		return ret;
	}

	ret = clk_prepare_enable(dit->clk);
	if (ret) {
		dev_err(dit->dev, "Failed to enable mod clock\n");
		goto err_exclusive_rate;
	}

	ret = reset_control_deassert(dit->rst);
	if (ret) {
		dev_err(dit->dev, "Failed to apply reset\n");
		goto err_disable_clk;
	}

	return 0;

err_disable_clk:
	clk_disable_unprepare(dit->clk);
err_exclusive_rate:
	clk_rate_exclusive_put(dit->clk);
	return ret;
}

static void aic_dit_init(struct aic_dit_dev *dit)
{
	dit_enable(dit);
	dit_qos_set(dit);
	dit_lut_set(dit);
	dit_int_enable(dit, true);
	dit_mot_det_enable(dit, false);
}

static inline struct aic_dit_ctx *aic_dit_file2ctx(struct file *file)
{
	return container_of(file->private_data, struct aic_dit_ctx, fh);
}

static int aic_dit_find_format(u32 pix_fmt, const struct dit_pix_fmt *fmts)
{
	unsigned int i;

	for (i = 0; fmts[i].pix_fmt != 0; i++)
		if (fmts[i].pix_fmt == pix_fmt)
			return fmts[i].dit_fmt;

	return -1;
}

static void aic_dit_prepare_format(struct v4l2_pix_format_mplane *pix_fmt)
{
	struct v4l2_plane_pix_format *plane = pix_fmt->plane_fmt;
	u32 height = pix_fmt->height;
	u32 width = pix_fmt->width;

	width = clamp(width, DIT_MIN_WIDTH, DIT_MAX_WIDTH);
	height = clamp(height, DIT_MIN_HEIGHT, DIT_MAX_HEIGHT);

	width = ALIGN(width, 2);
	pix_fmt->width = width;
	pix_fmt->height = height;

	plane[0].sizeimage = width * height;
	plane[0].bytesperline = width;

	if (!pix_fmt->num_planes)
		return;

	if (pix_fmt->num_planes < 2) {
		pr_err("Plane numbers: %d\n", pix_fmt->num_planes);
		return;
	}

	switch (pix_fmt->pixelformat) {
	case V4L2_PIX_FMT_YUV420M:
		plane[1].sizeimage = width * height / 4;
		plane[1].bytesperline = width / 2;
		if (pix_fmt->num_planes != 3) {
			pr_err("[%d] Invalid plane numbers: %d\n",
			       __LINE__, pix_fmt->num_planes);
			return;
		}
		plane[2].sizeimage = width * height / 4;
		plane[2].bytesperline = width / 2;
		break;

	case V4L2_PIX_FMT_YUV422P:
		plane[1].sizeimage = width * height / 2;
		plane[1].bytesperline = width / 2;
		if (pix_fmt->num_planes != 3) {
			pr_err("[%d] Invalid plane numbers: %d\n",
			       __LINE__, pix_fmt->num_planes);
			return;
		}
		plane[2].sizeimage = width * height / 2;
		plane[2].bytesperline = width / 2;
		break;

	case V4L2_PIX_FMT_NV12:
	case V4L2_PIX_FMT_NV21:
		plane[1].sizeimage = width * height / 2;
		plane[1].bytesperline = width;
		break;

	case V4L2_PIX_FMT_NV16:
	case V4L2_PIX_FMT_NV61:
	default:
		plane[1].sizeimage = width * height;
		plane[1].bytesperline = width;
		break;
	}
}

static int aic_dit_querycap(struct file *file, void *priv,
			    struct v4l2_capability *cap)
{
	strscpy(cap->driver, DEV_NAME, sizeof(cap->driver));
	strscpy(cap->card, DEV_NAME, sizeof(cap->card));
	snprintf(cap->bus_info, sizeof(cap->bus_info), "platform:%s", DEV_NAME);

	return 0;
}

static int aic_dit_enum_dst_fmt(struct file *file, void *priv,
			       struct v4l2_fmtdesc *f)
{
	if (f->index < ARRAY_SIZE(aic_dit_dst_fmt) - 1) {
		f->pixelformat = aic_dit_dst_fmt[f->index].pix_fmt;
		return 0;
	}

	return -EINVAL;
}

static int aic_dit_enum_src_fmt(struct file *file, void *priv,
				struct v4l2_fmtdesc *f)
{
	if (f->index < ARRAY_SIZE(aic_dit_src_fmt) - 1) {
		f->pixelformat = aic_dit_src_fmt[f->index].pix_fmt;
		return 0;
	}

	return -EINVAL;
}

static int aic_dit_enum_framesizes(struct file *file, void *priv,
				   struct v4l2_frmsizeenum *fsize)
{
	if (fsize->index != 0)
		return -EINVAL;

	if (aic_dit_find_format(fsize->pixel_format, aic_dit_src_fmt) < 0)
		return -EINVAL;

	fsize->type = V4L2_FRMSIZE_TYPE_STEPWISE;
	fsize->stepwise.min_width = DIT_MIN_WIDTH;
	fsize->stepwise.min_height = DIT_MIN_HEIGHT;
	fsize->stepwise.max_width = DIT_MAX_WIDTH;
	fsize->stepwise.max_height = DIT_MAX_HEIGHT;
	fsize->stepwise.step_width = 2;
	fsize->stepwise.step_height = 1;

	return 0;
}

static int aic_dit_g_fmt_vid_cap(struct file *file, void *priv,
				 struct v4l2_format *f)
{
	struct aic_dit_ctx *ctx = aic_dit_file2ctx(file);

	f->type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
	f->fmt.pix_mp = ctx->dst_pixfmt;
	return 0;
}

static int aic_dit_g_fmt_vid_out(struct file *file, void *priv,
				 struct v4l2_format *f)
{
	struct aic_dit_ctx *ctx = aic_dit_file2ctx(file);

	f->type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
	f->fmt.pix_mp = ctx->src_pixfmt;
	return 0;
}

static int aic_dit_try_fmt_vid_cap(struct file *file, void *priv,
				   struct v4l2_format *f)
{
	struct aic_dit_ctx *ctx = aic_dit_file2ctx(file);
	struct aic_dit_dev *dit = ctx->dit;
	int ret = 0;

	ret = aic_dit_find_format(f->fmt.pix.pixelformat, aic_dit_dst_fmt);
	if (ret < 0) {
		v4l2_warn(&dit->v4l2_dev, "Invalid fmt %#x, force to use %#x\n",
			  f->fmt.pix.pixelformat, aic_dit_dst_fmt[0].pix_fmt);
		f->fmt.pix.pixelformat = aic_dit_dst_fmt[0].pix_fmt;
		ret = aic_dit_dst_fmt[0].dit_fmt;
	}

	if (f->fmt.pix.field != V4L2_FIELD_NONE)
		f->fmt.pix.field = V4L2_FIELD_NONE;

	aic_dit_prepare_format(&f->fmt.pix_mp);
	return ret;
}

static int aic_dit_try_fmt_vid_out(struct file *file, void *priv,
				   struct v4l2_format *f)
{
	struct aic_dit_ctx *ctx = aic_dit_file2ctx(file);
	struct aic_dit_dev *dit = ctx->dit;
	int ret = 0;

	ret = aic_dit_find_format(f->fmt.pix.pixelformat, aic_dit_src_fmt);
	if (ret < 0) {
		v4l2_warn(&dit->v4l2_dev, "Invalid fmt %#x, force to use %#x\n",
			  f->fmt.pix.pixelformat, aic_dit_src_fmt[0].pix_fmt);
		f->fmt.pix.pixelformat = aic_dit_src_fmt[0].pix_fmt;
		ret = aic_dit_src_fmt[0].dit_fmt;
	}

	if (f->fmt.pix.field != V4L2_FIELD_INTERLACED_TB &&
	    f->fmt.pix.field != V4L2_FIELD_INTERLACED_BT &&
	    f->fmt.pix.field != V4L2_FIELD_INTERLACED)
		f->fmt.pix.field = V4L2_FIELD_INTERLACED;

	aic_dit_prepare_format(&f->fmt.pix_mp);
	return ret;
}

static int aic_dit_s_fmt_vid_cap(struct file *file, void *priv,
				 struct v4l2_format *f)
{
	struct aic_dit_ctx *ctx = aic_dit_file2ctx(file);
	struct vb2_queue *vq = NULL;
	int ret;

	ret = aic_dit_try_fmt_vid_cap(file, priv, f);
	if (ret < 0)
		return ret;
	else
		ctx->dst_fmt = ret;

	vq = v4l2_m2m_get_vq(ctx->fh.m2m_ctx, f->type);
	if (vb2_is_busy(vq))
		return -EBUSY;

	if (!aic_dit_fmt_match(&ctx->src_pixfmt, &f->fmt.pix_mp))
		return -EINVAL;

	ctx->dst_pixfmt = f->fmt.pix_mp;
	return 0;
}

static int aic_dit_s_fmt_vid_out(struct file *file, void *priv,
				 struct v4l2_format *f)
{
	struct aic_dit_ctx *ctx = aic_dit_file2ctx(file);
	struct vb2_queue *vq = NULL;
	int ret;

	ret = aic_dit_try_fmt_vid_out(file, priv, f);
	if (ret < 0)
		return ret;
	else
		ctx->src_fmt = ret;

	vq = v4l2_m2m_get_vq(ctx->fh.m2m_ctx, f->type);
	if (vb2_is_busy(vq))
		return -EBUSY;

	ctx->src_pixfmt = f->fmt.pix_mp;

	/* Propagate colorspace information to capture. */
	ctx->dst_pixfmt.colorspace = f->fmt.pix.colorspace;
	ctx->dst_pixfmt.xfer_func = f->fmt.pix.xfer_func;
	ctx->dst_pixfmt.ycbcr_enc = f->fmt.pix.ycbcr_enc;
	ctx->dst_pixfmt.quantization = f->fmt.pix.quantization;

	return 0;
}

static const struct v4l2_ioctl_ops aic_dit_ioctl_ops = {
	.vidioc_querycap		= aic_dit_querycap,

	.vidioc_enum_framesizes		= aic_dit_enum_framesizes,

	.vidioc_enum_fmt_vid_cap	= aic_dit_enum_dst_fmt,
	.vidioc_g_fmt_vid_cap_mplane	= aic_dit_g_fmt_vid_cap,
	.vidioc_try_fmt_vid_cap_mplane	= aic_dit_try_fmt_vid_cap,
	.vidioc_s_fmt_vid_cap_mplane	= aic_dit_s_fmt_vid_cap,

	.vidioc_enum_fmt_vid_out	= aic_dit_enum_src_fmt,
	.vidioc_g_fmt_vid_out_mplane	= aic_dit_g_fmt_vid_out,
	.vidioc_try_fmt_vid_out_mplane	= aic_dit_try_fmt_vid_out,
	.vidioc_s_fmt_vid_out_mplane	= aic_dit_s_fmt_vid_out,

	.vidioc_reqbufs			= v4l2_m2m_ioctl_reqbufs,
	.vidioc_querybuf		= v4l2_m2m_ioctl_querybuf,
	.vidioc_qbuf			= v4l2_m2m_ioctl_qbuf,
	.vidioc_dqbuf			= v4l2_m2m_ioctl_dqbuf,
	.vidioc_prepare_buf		= v4l2_m2m_ioctl_prepare_buf,
	.vidioc_create_bufs		= v4l2_m2m_ioctl_create_bufs,
	.vidioc_expbuf			= v4l2_m2m_ioctl_expbuf,

	.vidioc_streamon		= v4l2_m2m_ioctl_streamon,
	.vidioc_streamoff		= v4l2_m2m_ioctl_streamoff,
};

static int aic_dit_queue_setup(struct vb2_queue *vq, unsigned int *nbuffers,
			       unsigned int *nplanes, unsigned int sizes[],
			       struct device *alloc_devs[])
{
	struct aic_dit_ctx *ctx = vb2_get_drv_priv(vq);
	struct v4l2_pix_format_mplane *pix_fmt = NULL;

	if (V4L2_TYPE_IS_OUTPUT(vq->type))
		pix_fmt = &ctx->src_pixfmt;
	else
		pix_fmt = &ctx->dst_pixfmt;

	if (*nplanes) {
		if (sizes[0] < pix_fmt->plane_fmt[0].sizeimage)
			return -EINVAL;
		if (sizes[1] < pix_fmt->plane_fmt[1].sizeimage)
			return -EINVAL;
		if (sizes[2] && (sizes[1] < pix_fmt->plane_fmt[2].sizeimage))
			return -EINVAL;
	} else {
		sizes[0] = pix_fmt->plane_fmt[0].sizeimage;
		sizes[1] = pix_fmt->plane_fmt[1].sizeimage;
		if (pix_fmt->plane_fmt[2].sizeimage) {
			sizes[2] = pix_fmt->plane_fmt[2].sizeimage;
			*nplanes = 3;
		} else {
			*nplanes = 2;
		}
	}

	return 0;
}

static int aic_dit_buf_prepare(struct vb2_buffer *vb)
{
	struct vb2_queue *vq = vb->vb2_queue;
	struct aic_dit_ctx *ctx = vb2_get_drv_priv(vq);
	struct v4l2_pix_format_mplane *pix_fmt = NULL;

	if (V4L2_TYPE_IS_OUTPUT(vq->type))
		pix_fmt = &ctx->src_pixfmt;
	else
		pix_fmt = &ctx->dst_pixfmt;

	for (int i = 0; i < DIT_MIN_SRC_BUF_NUM; i++) {
		if (!pix_fmt->plane_fmt[i].sizeimage)
			continue;

		if (vb2_plane_size(vb, i) < pix_fmt->plane_fmt[i].sizeimage)
			return -EINVAL;

		vb2_set_plane_payload(vb, i, pix_fmt->plane_fmt[i].sizeimage);
	}

	return 0;
}

static void aic_dit_buf_queue(struct vb2_buffer *vb)
{
	struct vb2_v4l2_buffer *vbuf = to_vb2_v4l2_buffer(vb);
	struct aic_dit_ctx *ctx = vb2_get_drv_priv(vb->vb2_queue);

	v4l2_m2m_buf_queue(ctx->fh.m2m_ctx, vbuf);
}

static void aic_dit_queue_cleanup(struct vb2_queue *vq, u32 state)
{
	struct aic_dit_ctx *ctx = vb2_get_drv_priv(vq);
	struct vb2_v4l2_buffer *vbuf = NULL;

	do {
		if (V4L2_TYPE_IS_OUTPUT(vq->type))
			vbuf = v4l2_m2m_src_buf_remove(ctx->fh.m2m_ctx);
		else
			vbuf = v4l2_m2m_dst_buf_remove(ctx->fh.m2m_ctx);

		if (vbuf)
			v4l2_m2m_buf_done(vbuf, state);
	} while (vbuf);

	if (V4L2_TYPE_IS_OUTPUT(vq->type) && ctx->prev)
		v4l2_m2m_buf_done(ctx->prev, state);
}

static int aic_dit_start_streaming(struct vb2_queue *vq, unsigned int count)
{
	struct aic_dit_ctx *ctx = vb2_get_drv_priv(vq);
	struct device *dev = ctx->dit->dev;
	u32 flag_size = ctx->src_pixfmt.width * ctx->src_pixfmt.height / 8;
	int ret;

	if (V4L2_TYPE_IS_OUTPUT(vq->type)) {
		ret = pm_runtime_resume_and_get(dev);
		if (ret < 0) {
			dev_err(dev, "Failed to enable module\n");
			goto err_runtime_get;
		}

		ctx->prev = NULL;
		ctx->aborting = false;

		ctx->flag0_buf_vir = dma_alloc_coherent(dev, flag_size,
							&ctx->flag0_buf_dma,
							GFP_KERNEL);
		if (!ctx->flag0_buf_vir) {
			ret = -ENOMEM;
			goto err_no_mem1;
		}

		ctx->flag1_buf_vir = dma_alloc_coherent(dev, flag_size,
							&ctx->flag1_buf_dma,
							GFP_KERNEL);
		if (!ctx->flag1_buf_vir) {
			ret = -ENOMEM;
			goto err_no_mem2;
		}
	}

	ctx->dit->streaming = true;
	return 0;

err_no_mem2:
	dma_free_coherent(dev, flag_size, ctx->flag0_buf_vir,
			  ctx->flag0_buf_dma);
err_no_mem1:
	pm_runtime_put(dev);
err_runtime_get:
	aic_dit_queue_cleanup(vq, VB2_BUF_STATE_QUEUED);

	return ret;
}

static void aic_dit_stop_streaming(struct vb2_queue *vq)
{
	struct aic_dit_ctx *ctx = vb2_get_drv_priv(vq);
	u32 flag_size = ctx->src_pixfmt.width * ctx->src_pixfmt.height / 8;

	if (V4L2_TYPE_IS_OUTPUT(vq->type)) {
		struct device *dev = ctx->dit->dev;

		dma_free_coherent(dev, flag_size, ctx->flag0_buf_vir,
				  ctx->flag0_buf_dma);
		dma_free_coherent(dev, flag_size, ctx->flag1_buf_vir,
				  ctx->flag1_buf_dma);

		pm_runtime_put(dev);
	}

	aic_dit_queue_cleanup(vq, VB2_BUF_STATE_ERROR);
	ctx->dit->streaming = false;
}

static const struct vb2_ops aic_dit_qops = {
	.queue_setup		= aic_dit_queue_setup,
	.buf_prepare		= aic_dit_buf_prepare,
	.buf_queue		= aic_dit_buf_queue,
	.start_streaming	= aic_dit_start_streaming,
	.stop_streaming		= aic_dit_stop_streaming,
	.wait_prepare		= vb2_ops_wait_prepare,
	.wait_finish		= vb2_ops_wait_finish,
};

static int aic_dit_queue_init(void *priv, struct vb2_queue *src_vq,
			      struct vb2_queue *dst_vq)
{
	struct aic_dit_ctx *ctx = priv;
	int ret = 0;

	src_vq->type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
	src_vq->io_modes = VB2_MMAP | VB2_DMABUF;
	src_vq->drv_priv = ctx;
	src_vq->buf_struct_size = sizeof(struct v4l2_m2m_buffer);
	src_vq->min_buffers_needed = DIT_MIN_SRC_BUF_NUM;
	src_vq->ops = &aic_dit_qops;
	src_vq->mem_ops = &vb2_dma_contig_memops;
	src_vq->timestamp_flags = V4L2_BUF_FLAG_TIMESTAMP_COPY;
	src_vq->lock = &ctx->dit->mutex;
	src_vq->dev = ctx->dit->dev;

	ret = vb2_queue_init(src_vq);
	if (ret)
		return ret;

	dst_vq->type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
	dst_vq->io_modes = VB2_MMAP | VB2_DMABUF;
	dst_vq->drv_priv = ctx;
	dst_vq->buf_struct_size = sizeof(struct v4l2_m2m_buffer);
	dst_vq->min_buffers_needed = DIT_MIN_DST_BUF_NUM;
	dst_vq->ops = &aic_dit_qops;
	dst_vq->mem_ops = &vb2_dma_contig_memops;
	dst_vq->timestamp_flags = V4L2_BUF_FLAG_TIMESTAMP_COPY;
	dst_vq->lock = &ctx->dit->mutex;
	dst_vq->dev = ctx->dit->dev;

	ret = vb2_queue_init(dst_vq);
	if (ret) {
		vb2_queue_release(src_vq);
		return ret;
	}

	return 0;
}

static int aic_dit_fops_open(struct file *file)
{
	struct aic_dit_dev *dit = video_drvdata(file);
	struct aic_dit_ctx *ctx = NULL;
	int ret = 0;

	if (mutex_lock_interruptible(&dit->mutex))
		return -ERESTARTSYS;

	ctx = kzalloc(sizeof(*ctx), GFP_KERNEL);
	if (!ctx) {
		mutex_unlock(&dit->mutex);
		return -ENOMEM;
	}

	/* src: default output format */
	ctx->src_pixfmt.pixelformat = aic_dit_src_fmt[0].pix_fmt;
	ctx->src_pixfmt.field  = V4L2_FIELD_INTERLACED;
	ctx->src_pixfmt.width  = DIT_DFT_WIDTH;
	ctx->src_pixfmt.height = DIT_DFT_HEIGHT;
	aic_dit_prepare_format(&ctx->src_pixfmt);

	/* dst: default capture format */
	ctx->dst_pixfmt.pixelformat = aic_dit_dst_fmt[0].pix_fmt;
	ctx->dst_pixfmt.field  = V4L2_FIELD_NONE;
	ctx->dst_pixfmt.width  = DIT_DFT_WIDTH;
	ctx->dst_pixfmt.height = DIT_DFT_HEIGHT;
	aic_dit_prepare_format(&ctx->dst_pixfmt);

	v4l2_fh_init(&ctx->fh, video_devdata(file));
	file->private_data = &ctx->fh;
	ctx->dit = dit;

	ctx->fh.m2m_ctx = v4l2_m2m_ctx_init(dit->m2m_dev, ctx,
					    &aic_dit_queue_init);
	if (IS_ERR(ctx->fh.m2m_ctx)) {
		ret = PTR_ERR(ctx->fh.m2m_ctx);
		goto err_free;
	}

	if (aic_dit_clk_enable(dit, true))
		goto err_free;

	aic_dit_init(dit);

	v4l2_fh_add(&ctx->fh);

	dit->enable = true;
	motion_count = 0;
	mutex_unlock(&dit->mutex);
	return 0;

err_free:
	kfree(ctx);
	mutex_unlock(&dit->mutex);

	return ret;
}

static int aic_dit_fops_release(struct file *file)
{
	struct aic_dit_dev *dit = video_drvdata(file);
	struct aic_dit_ctx *ctx = container_of(file->private_data,
					       struct aic_dit_ctx, fh);

	mutex_lock(&dit->mutex);

	aic_dit_clk_enable(dit, false);

	v4l2_fh_del(&ctx->fh);
	v4l2_fh_exit(&ctx->fh);
	v4l2_m2m_ctx_release(ctx->fh.m2m_ctx);

	kfree(ctx);

	dit->enable = false;
	mutex_unlock(&dit->mutex);

	return 0;
}

static const struct v4l2_file_operations aic_dit_fops = {
	.owner		= THIS_MODULE,
	.open		= aic_dit_fops_open,
	.release	= aic_dit_fops_release,
	.poll		= v4l2_m2m_fop_poll,
	.unlocked_ioctl	= video_ioctl2,
	.mmap		= v4l2_m2m_fop_mmap,
};

static const struct video_device aic_dit_vid_dev = {
	.name		= DEV_NAME,
	.vfl_dir	= VFL_DIR_M2M,
	.fops		= &aic_dit_fops,
	.ioctl_ops	= &aic_dit_ioctl_ops,
	.minor		= -1,
	.release	= video_device_release_empty,
	.device_caps	= V4L2_CAP_VIDEO_M2M | V4L2_CAP_STREAMING,
};

static const struct v4l2_m2m_ops aic_dit_m2m_ops = {
	.device_run	= aic_dit_device_run,
	.job_abort	= aic_dit_m2m_job_abort,
};

static int aic_dit_probe(struct platform_device *pdev)
{
	struct aic_dit_dev *dit = NULL;
	struct video_device *vfd = NULL;
	int irq, ret;

	dit = devm_kzalloc(&pdev->dev, sizeof(struct aic_dit_dev), GFP_KERNEL);
	if (!dit)
		return -ENOMEM;

	dit->vid_dev = aic_dit_vid_dev;
	dit->dev = &pdev->dev;

	irq = platform_get_irq(pdev, 0);
	if (irq <= 0)
		return irq;

	ret = devm_request_irq(dit->dev, irq, aic_dit_isr,
			       0, dev_name(dit->dev), dit);
	if (ret) {
		dev_err(dit->dev, "Failed to request IRQ\n");
		return ret;
	}

	dit->regs = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(dit->regs))
		return PTR_ERR(dit->regs);

	dit->clk = devm_clk_get(dit->dev, NULL);
	if (IS_ERR(dit->clk)) {
		dev_err(dit->dev, "Failed to get mod clock\n");
		return PTR_ERR(dit->clk);
	}

	ret = of_property_read_u32(dit->dev->of_node, "clock-rate", &dit->clk_rate);
	if (ret) {
		dev_err(dit->dev, "Can't parse clock-rate\n");
		return ret;
	}

	dit->rst = devm_reset_control_get(dit->dev, NULL);
	if (IS_ERR(dit->rst)) {
		dev_err(dit->dev, "Failed to get reset control\n");
		return PTR_ERR(dit->rst);
	}

	mutex_init(&dit->mutex);

	ret = v4l2_device_register(&pdev->dev, &dit->v4l2_dev);
	if (ret) {
		dev_err(dit->dev, "Failed to register V4L2 device\n");
		return ret;
	}

	vfd = &dit->vid_dev;
	vfd->lock = &dit->mutex;
	vfd->v4l2_dev = &dit->v4l2_dev;

	snprintf(vfd->name, sizeof(vfd->name), "%s", aic_dit_vid_dev.name);
	video_set_drvdata(vfd, dit);

	ret = video_register_device(vfd, VFL_TYPE_VIDEO, 0);
	if (ret) {
		v4l2_err(&dit->v4l2_dev, "Failed to register video device\n");
		goto err_v4l2;
	}

	v4l2_info(&dit->v4l2_dev, "Device registered as /dev/video%d\n", vfd->num);

	dit->m2m_dev = v4l2_m2m_init(&aic_dit_m2m_ops);
	if (IS_ERR(dit->m2m_dev)) {
		v4l2_err(&dit->v4l2_dev, "Failed to initialize V4L2 M2M device\n");
		ret = PTR_ERR(dit->m2m_dev);
		goto err_video;
	}

	platform_set_drvdata(pdev, dit);
	pm_runtime_enable(dit->dev);

	return 0;

err_video:
	video_unregister_device(&dit->vid_dev);
err_v4l2:
	v4l2_device_unregister(&dit->v4l2_dev);
	return ret;
}

static void aic_dit_remove(struct platform_device *pdev)
{
	struct aic_dit_dev *dit = platform_get_drvdata(pdev);

	v4l2_m2m_release(dit->m2m_dev);
	video_unregister_device(&dit->vid_dev);
	v4l2_device_unregister(&dit->v4l2_dev);

	pm_runtime_force_suspend(&pdev->dev);
}

static int aic_dit_runtime_resume(struct device *device)
{
	struct aic_dit_dev *dit = dev_get_drvdata(device);

	if (!dit->enable)
		return 0;

	if (aic_dit_clk_enable(dit, true))
		return -1;

	aic_dit_init(dit);
	return 0;
}

static int aic_dit_runtime_suspend(struct device *device)
{
	struct aic_dit_dev *dit = dev_get_drvdata(device);

	if (dit->streaming) {
		dev_err(dit->dev, "DIT is busy, failed to do suspend\n");
		return -1;
	}

	if (!dit->enable)
		return 0;

	return aic_dit_clk_enable(dit, false);
}

static const struct of_device_id aic_dit_dt_match[] = {
	{ .compatible = "artinchip,aic-dit-v1.0" },
	{ .compatible = "artinchip,aic-dit-v1.1" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, aic_dit_dt_match);

static const struct dev_pm_ops aic_dit_pm_ops = {
	.runtime_resume		= aic_dit_runtime_resume,
	.runtime_suspend	= aic_dit_runtime_suspend,
};

static struct platform_driver aic_dit_driver = {
	.probe		= aic_dit_probe,
	.remove_new	= aic_dit_remove,
	.driver		= {
		.name		= DEV_NAME,
		.of_match_table	= aic_dit_dt_match,
		.pm		= &aic_dit_pm_ops,
	},
};
module_platform_driver(aic_dit_driver);

MODULE_DESCRIPTION("ArtInChip DIT driver");
MODULE_AUTHOR("Matteo <duanmt@artinchip.com>");
MODULE_LICENSE("GPL v2");
