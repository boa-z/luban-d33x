/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * author: <che.jiang@artinchip.com>
 * Desc: aic_video_dvp — V4L2 DVP capture implementation
 *
 * Buffer model: V4L2 MMAP → EXPBUF → mmap
 */

#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <linux/v4l2-subdev.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "aic_video_in.h"
#include "mpp_log.h"
#include "mpp_mem.h"
#include "mpp_time.h"

struct aic_vin_priv {
	struct aic_vin base;

	int video_fd;
	int sensor_fd;
	int vin_fd;
	enum aic_vin_type vin_type;

	int width;
	int height;
	int pix_fmt;
	int framerate;
	int buf_num;
	int nplanes;
	int streaming;

	int plane_stride[3];
	int plane_size[3];

	struct aic_vin_buf caps_bufs[AIC_VIN_BUF_NUM_MAX];
	int buf_queued[AIC_VIN_BUF_NUM_MAX];
};

static int dvp_stop(struct aic_vin *v);

static int dvp_init(struct aic_vin *v, int dev_id,
		    enum aic_vin_type vin_type)
{
	struct aic_vin_priv *p = (struct aic_vin_priv *)v;
	char sensor_dev[32] = "/dev/v4l-subdev0";
	char vin_dev[32] = "/dev/v4l-subdev1";
	char video_dev[32] = "/dev/video0";

	p->vin_type = vin_type;
	p->video_fd = -1;
	p->sensor_fd = -1;
	p->vin_fd = -1;

	p->sensor_fd = open(sensor_dev, O_RDWR);
	if (p->sensor_fd < 0) {
		loge("open %s failed: %s", sensor_dev, strerror(errno));
		goto err;
	}

	p->video_fd = open(video_dev, O_RDWR);
	if (p->video_fd < 0) {
		loge("open %s failed: %s", video_dev, strerror(errno));
		goto err;
	}

	p->vin_fd = open(vin_dev, O_RDWR);
	if (p->vin_fd < 0) {
		logw("open %s failed (non-fatal): %s", vin_dev, strerror(errno));
		/* non-fatal: some pipelines don't expose a separate subdev */
	}

	logi("dvp init: dev_id=%d video=%s sensor=%s type=%s", dev_id,
	     video_dev, sensor_dev,
	     vin_type == AIC_VIN_DVP ? "DVP" : "CSI");
	return 0;

err:
	if (p->video_fd >= 0) {
		close(p->video_fd);
		p->video_fd = -1;
	}
	if (p->sensor_fd >= 0) {
		close(p->sensor_fd);
		p->sensor_fd = -1;
	}
	if (p->vin_fd >= 0) {
		close(p->vin_fd);
		p->vin_fd = -1;
	}
	return -1;
}

static int dvp_destroy(struct aic_vin *v)
{
	struct aic_vin_priv *p = (struct aic_vin_priv *)v;

	if (p->streaming)
		dvp_stop(v);

	if (p->video_fd >= 0) {
		close(p->video_fd);
		p->video_fd = -1;
	}
	if (p->sensor_fd >= 0) {
		close(p->sensor_fd);
		p->sensor_fd = -1;
	}
	if (p->vin_fd >= 0) {
		close(p->vin_fd);
		p->vin_fd = -1;
	}
	mpp_free(p);
	return 0;
}

static int dvp_set_attr(struct aic_vin *v,
			struct aic_vin_attr *attr)
{
	struct aic_vin_priv *p = (struct aic_vin_priv *)v;
	struct v4l2_subdev_frame_interval fi;
	struct v4l2_subdev_format sf;
	struct v4l2_format f;
	uint32_t v4l2_pixfmt;
	int ret;

	p->buf_num = attr->buf_num;
	if (p->buf_num < 1)
		p->buf_num = 3;
	if (p->buf_num > AIC_VIN_BUF_NUM_MAX)
		p->buf_num = AIC_VIN_BUF_NUM_MAX;

	p->pix_fmt = attr->pix_fmt;
	p->framerate = attr->framerate;

	switch (attr->pix_fmt) {
	case MPP_FMT_NV21:
		v4l2_pixfmt = V4L2_PIX_FMT_NV21;
		p->nplanes = 2;
		break;
	case MPP_FMT_NV12:
	default:
		v4l2_pixfmt = V4L2_PIX_FMT_NV12;
		p->nplanes = 2;
		break;
	}

	/* sensor format (G_FMT first, change only if needed) */
	memset(&sf, 0, sizeof(sf));
	sf.pad = 0;
	sf.which = V4L2_SUBDEV_FORMAT_ACTIVE;
	ret = ioctl(p->sensor_fd, VIDIOC_SUBDEV_G_FMT, &sf);
	if (ret == 0 && ((int)sf.format.width != attr->width ||
			 (int)sf.format.height != attr->height)) {
		sf.format.width = attr->width;
		sf.format.height = attr->height;
		if (ioctl(p->sensor_fd, VIDIOC_SUBDEV_S_FMT, &sf) < 0)
			logw("sensor S_FMT failed");
		/* Read back actual sensor resolution after negotiation */
		ioctl(p->sensor_fd, VIDIOC_SUBDEV_G_FMT, &sf);
	}

	/* framerate */
	memset(&fi, 0, sizeof(fi));
	fi.pad = 0;
	ioctl(p->sensor_fd, VIDIOC_SUBDEV_G_FRAME_INTERVAL, &fi);
	if (fi.interval.denominator != (uint32_t)attr->framerate) {
		fi.interval.numerator = 1;
		fi.interval.denominator = attr->framerate;
		ioctl(p->sensor_fd, VIDIOC_SUBDEV_S_FRAME_INTERVAL, &fi);
	}

	/* propagate sensor format to VIN/DVP subdev */
	if (p->vin_fd >= 0) {
		memset(&sf, 0, sizeof(sf));
		sf.pad = 0;
		sf.which = V4L2_SUBDEV_FORMAT_ACTIVE;
		if (ioctl(p->sensor_fd, VIDIOC_SUBDEV_G_FMT, &sf) == 0)
			ioctl(p->vin_fd, VIDIOC_SUBDEV_S_FMT, &sf);
	}

	/* video capture format — use sensor's actual resolution */
	memset(&f, 0, sizeof(f));
	f.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
	f.fmt.pix_mp.width = sf.format.width;
	f.fmt.pix_mp.height = sf.format.height;
	f.fmt.pix_mp.pixelformat = v4l2_pixfmt;
	f.fmt.pix_mp.num_planes = p->nplanes;
	f.fmt.pix_mp.field = V4L2_FIELD_NONE;

	ret = ioctl(p->video_fd, VIDIOC_S_FMT, &f);
	if (ret < 0) {
		loge("VIDIOC_S_FMT failed: %s", strerror(errno));
		return -1;
	}

	p->width = f.fmt.pix_mp.width;
	p->height = f.fmt.pix_mp.height;

	for (int i = 0; i < p->nplanes; i++) {
		p->plane_stride[i] = f.fmt.pix_mp.plane_fmt[i].bytesperline;
		p->plane_size[i] = f.fmt.pix_mp.plane_fmt[i].sizeimage;
	}

	logi("sensor: %dx%d code=0x%x,"
		"capture: %dx%d fmt=0x%x nplanes=%d stride=%d,%d size=%d,%d",
	     sf.format.width, sf.format.height, sf.format.code,
	     p->width, p->height, v4l2_pixfmt, p->nplanes,
	     p->plane_stride[0], p->plane_stride[1],
	     p->plane_size[0], p->plane_size[1]);
	return 0;
}

static int dvp_get_attr(struct aic_vin *v,
			struct aic_vin_attr *attr)
{
	struct aic_vin_priv *p = (struct aic_vin_priv *)v;

	attr->width = p->width;
	attr->height = p->height;
	attr->pix_fmt = p->pix_fmt;
	attr->framerate = p->framerate;
	attr->buf_num = p->buf_num;
	return 0;
}

static int dvp_start(struct aic_vin *v)
{
	struct aic_vin_priv *p = (struct aic_vin_priv *)v;
	int type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
	struct v4l2_requestbuffers req;
	struct v4l2_plane planes[3];
	struct v4l2_buffer buf;
	int i, j, ret;

	if (p->streaming)
		return 0;

	/* 1. REQBUFS — kernel allocates MMAP buffers */
	memset(&req, 0, sizeof(req));
	req.type = type;
	req.memory = V4L2_MEMORY_MMAP;
	req.count = p->buf_num;
	ret = ioctl(p->video_fd, VIDIOC_REQBUFS, &req);
	if (ret < 0) {
		loge("VIDIOC_REQBUFS failed: %s", strerror(errno));
		return -1;
	}

	/* 2. EXPBUF + QUERYBUF + mmap per buffer */
	for (i = 0; i < p->buf_num; i++) {
		/* export each plane to dmabuf fd */
		for (j = 0; j < p->nplanes; j++) {
			struct v4l2_exportbuffer expbuf;
			memset(&expbuf, 0, sizeof(expbuf));
			expbuf.type = type;
			expbuf.index = i;
			expbuf.plane = j;
			ret = ioctl(p->video_fd, VIDIOC_EXPBUF, &expbuf);
			if (ret < 0) {
				loge("EXPBUF %d/%d failed: %s", i, j,
				     strerror(errno));
				goto free_fds;
			}
			p->caps_bufs[i].fd[j] = expbuf.fd;
		}

		/* query buffer to get plane offsets, then mmap */
		memset(planes, 0, sizeof(planes));
		memset(&buf, 0, sizeof(buf));
		buf.type = type;
		buf.memory = V4L2_MEMORY_DMABUF;
		buf.index = i;
		buf.length = p->nplanes;
		buf.m.planes = planes;

		ret = ioctl(p->video_fd, VIDIOC_QUERYBUF, &buf);
		if (ret < 0) {
			loge("QUERYBUF %d failed: %s", i, strerror(errno));
			goto free_fds;
		}

		for (j = 0; j < p->nplanes; j++) {
			p->caps_bufs[i].stride[j] = p->plane_stride[j];
			p->caps_bufs[i].vaddr[j] = mmap(
			    NULL, planes[j].length, PROT_READ | PROT_WRITE,
			    MAP_SHARED, p->video_fd, planes[j].m.mem_offset);
			if (p->caps_bufs[i].vaddr[j] == MAP_FAILED) {
				loge("mmap %d/%d failed: %s", i, j,
				     strerror(errno));
				p->caps_bufs[i].vaddr[j] = NULL;
				goto free_fds;
			}
			p->caps_bufs[i].size += planes[j].length;
		}
		p->caps_bufs[i].nplanes = p->nplanes;
		p->caps_bufs[i].width = p->width;
		p->caps_bufs[i].height = p->height;
		p->caps_bufs[i].index = i;

		/* QBUF */
		memset(planes, 0, sizeof(planes));
		memset(&buf, 0, sizeof(buf));
		buf.type = type;
		buf.memory = V4L2_MEMORY_MMAP;
		buf.index = i;
		buf.length = p->nplanes;
		buf.m.planes = planes;

		ret = ioctl(p->video_fd, VIDIOC_QBUF, &buf);
		if (ret < 0) {
			loge("QBUF %d failed: %s", i, strerror(errno));
			goto free_fds;
		}
		p->buf_queued[i] = 1;
	}

	/* 3. STREAMON */
	ret = ioctl(p->video_fd, VIDIOC_STREAMON, &type);
	if (ret < 0) {
		loge("VIDIOC_STREAMON failed: %s", strerror(errno));
		goto free_fds;
	}

	p->streaming = 1;
	logi("dvp capture started: %d bufs, %dx%d", p->buf_num, p->width,
	     p->height);
	return 0;

free_fds:
	for (i = 0; i < p->buf_num; i++) {
		for (j = 0; j < p->nplanes; j++) {
			if (p->caps_bufs[i].vaddr[j]) {
				munmap(p->caps_bufs[i].vaddr[j],
				       p->plane_size[j]);
				p->caps_bufs[i].vaddr[j] = NULL;
			}
			if (p->caps_bufs[i].fd[j] > 0) {
				close(p->caps_bufs[i].fd[j]);
				p->caps_bufs[i].fd[j] = -1;
			}
		}
	}
	return -1;
}

static int dvp_stop(struct aic_vin *v)
{
	struct aic_vin_priv *p = (struct aic_vin_priv *)v;
	int type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
	int i, j;

	if (!p->streaming)
		return 0;

	ioctl(p->video_fd, VIDIOC_STREAMOFF, &type);
	p->streaming = 0;

	for (i = 0; i < p->buf_num; i++) {
		for (j = 0; j < p->nplanes; j++) {
			if (p->caps_bufs[i].vaddr[j]) {
				munmap(p->caps_bufs[i].vaddr[j],
				       p->plane_size[j]);
				p->caps_bufs[i].vaddr[j] = NULL;
			}
			if (p->caps_bufs[i].fd[j] > 0) {
				close(p->caps_bufs[i].fd[j]);
				p->caps_bufs[i].fd[j] = -1;
			}
		}
		p->caps_bufs[i].width = 0;
		p->caps_bufs[i].height = 0;
		p->buf_queued[i] = 0;
	}
	return 0;
}

static int dvp_get_frame(struct aic_vin *v,
			 struct aic_vin_buf *buf)
{
	struct aic_vin_priv *p = (struct aic_vin_priv *)v;
	struct v4l2_plane planes[3];
	struct v4l2_buffer vb;
	int ret;

	if (!p->streaming)
		return -1;

	memset(&vb, 0, sizeof(vb));
	memset(planes, 0, sizeof(planes));
	vb.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
	vb.memory = V4L2_MEMORY_MMAP;
	vb.m.planes = planes;
	vb.length = p->nplanes;

	ret = ioctl(p->video_fd, VIDIOC_DQBUF, &vb);
	if (ret < 0) {
		loge("VIDIOC_DQBUF failed: %s", strerror(errno));
		return -1;
	}

	p->buf_queued[vb.index] = 0;

	memcpy(buf, &p->caps_bufs[vb.index], sizeof(*buf));
	buf->pts = mpp_get_time_us();
	buf->size = 0;
	for (int j = 0; j < p->nplanes; j++)
		buf->size += planes[j].bytesused;

	logi("get_frame[%d]: %dx%d stride=%d,%d size=%d nplanes=%d fd=%d,%d",
	     vb.index, buf->width, buf->height,
	     buf->stride[0], buf->stride[1], buf->size, buf->nplanes,
	     buf->fd[0], buf->fd[1]);

	return 0;
}

static int dvp_put_frame(struct aic_vin *v,
			 struct aic_vin_buf *buf)
{
	struct aic_vin_priv *p = (struct aic_vin_priv *)v;
	struct v4l2_plane planes[3];
	struct v4l2_buffer vb;
	int i = buf->index;

	if (!p->streaming || i >= p->buf_num || p->buf_queued[i])
		return -1;

	memset(&vb, 0, sizeof(vb));
	memset(planes, 0, sizeof(planes));
	vb.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
	vb.memory = V4L2_MEMORY_MMAP;
	vb.index = i;
	vb.length = p->nplanes;
	vb.m.planes = planes;

	if (ioctl(p->video_fd, VIDIOC_QBUF, &vb) < 0) {
		loge("QBUF %d failed: %s", i, strerror(errno));
		return -1;
	}
	p->buf_queued[i] = 1;
	return 0;
}

int aic_vin_create(struct aic_vin **vin)
{
	struct aic_vin_priv *p;

	p = (struct aic_vin_priv *)mpp_alloc(sizeof(*p));
	if (!p) {
		loge("mpp_alloc failed");
		*vin = NULL;
		return -1;
	}
	memset(p, 0, sizeof(*p));

	p->base.init = dvp_init;
	p->base.destroy = dvp_destroy;
	p->base.set_attr = dvp_set_attr;
	p->base.get_attr = dvp_get_attr;
	p->base.start = dvp_start;
	p->base.stop = dvp_stop;
	p->base.get_frame = dvp_get_frame;
	p->base.put_frame = dvp_put_frame;

	p->video_fd = -1;
	p->sensor_fd = -1;
	p->vin_fd = -1;

	*vin = &p->base;
	return 0;
}
