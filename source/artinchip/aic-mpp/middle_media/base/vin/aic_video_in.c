/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * author: <che.jiang@artinchip.com>
 * Desc: aic_video_in — VIN (Video Input) capture implementation (DVP / CSI)
 *
 * Buffer model:
 *   V4L2 MMAP → EXPBUF → mmap
 *
 * Pipeline:
 *   Sensor subdev → VIN subdev (DVP/CSI) → Video capture device
 *
 * Compared with aic_video_dvp.c, this implementation adds:
 *  - Sensor → VIN subdev format negotiation and propagation
 *  - Re-read actual sensor format after S_FMT for robust negotiation
 */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <linux/videodev2.h>
#include <linux/v4l2-subdev.h>
#include <linux/media-bus-format.h>

#include "aic_video_in.h"
#include "mpp_log.h"
#include "mpp_mem.h"
#include "mpp_time.h"
#include "mpp_comm.h"

#define VIN_HW_DROP_MODE
#define VIN_FRAME_OFFSET_NODE	"frame_offset"
#define VIN_FRAME_OFFSET_MAX	0x3FFF
#define MAX_FRAME_DROP 	10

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
	int frame_drop;

	int plane_stride[3];
	int plane_size[3];
	int plane_len[3];

	char sensor_dev[32];
	char vin_dev[32];
	char video_dev[32];

	struct aic_vin_buf caps_bufs[AIC_VIN_BUF_NUM_MAX];
	int buf_queued[AIC_VIN_BUF_NUM_MAX];
};

#ifdef VIN_HW_DROP_MODE
/* The sysfs directory of each VIN controller */
struct aic_vin_sysfs {
	enum aic_vin_type type;
	const char *dir;
};
struct aic_vin_sysfs g_vin_sysfs[] = {
	{AIC_VIN_DVP, "/sys/bus/platform/drivers/aic-dvp"},
	{AIC_VIN_CSI, "/sys/bus/platform/drivers/aic-csi"},
};
#endif

static int vin_stop(struct aic_vin *v);

#ifdef VIN_HW_DROP_MODE
static int set_frame_offset(enum aic_vin_type type, int offset)
{
	char path[512] = {0}, buf[32] = {0};
	bool found = false;
	struct dirent *ent;
	int fd, len, ret = 0, i;
	DIR *dir;

	if (offset < 0 || offset > VIN_FRAME_OFFSET_MAX) {
		loge("Invalid frame offset: %d", offset);
		return -1;
	}

	for (i = 0; i < MPP_ARRAY_ELEMS(g_vin_sysfs); i++) {
		if (g_vin_sysfs[i].type != type)
			continue;

		dir = opendir(g_vin_sysfs[i].dir);
		if (!dir) {
			loge("Failed to open %s: %s", g_vin_sysfs[i].dir,
			     strerror(errno));
			return -1;
		}

		while ((ent = readdir(dir))) {
			if (ent->d_name[0] == '.')
				continue;

			snprintf(path, sizeof(path), "%s/%s/%s",
				 g_vin_sysfs[i].dir, ent->d_name,
				 VIN_FRAME_OFFSET_NODE);
			fd = open(path, O_RDWR);
			if (fd < 0)
				continue;

			found = true;
			len = snprintf(buf, sizeof(buf), "%d", offset);
			if (write(fd, buf, len) != len) {
				loge("Failed to write %s: %s", path,
				     strerror(errno));
				ret = -1;
			} else {
				memset(buf, 0, sizeof(buf));
				/* logi() is compiled out by default, use printf */
				if (read(fd, buf, sizeof(buf) - 1) > 0)
					printf("[VIN] %s: %s = %s", ent->d_name,
					       VIN_FRAME_OFFSET_NODE, buf);
			}
			close(fd);
		}

		closedir(dir);
		break;
	}

	if (!found) {
		loge("No '%s' node found in the %s driver",
		     VIN_FRAME_OFFSET_NODE,
		     type == AIC_VIN_DVP ? "DVP" : "CSI");
		return -1;
	}

	return ret;
}
#endif

static int vin_find_devnode(const char *name, char *path, size_t len)
{
	char name_path[256], dev_node[256], node_name[32], buf[64];
	struct dirent *ent;
	ssize_t n;
	DIR *dir;
	int fd, ret = -1;

	dir = opendir("/sys/class/video4linux");
	if (!dir)
		return -1;

	while ((ent = readdir(dir))) {
		if (ent->d_name[0] == '.')
			continue;

		snprintf(node_name, sizeof(node_name), "%.31s", ent->d_name);
		snprintf(name_path, sizeof(name_path),
			 "/sys/class/video4linux/%s/name", node_name);
		fd = open(name_path, O_RDONLY);
		if (fd < 0)
			continue;

		n = read(fd, buf, sizeof(buf) - 1);
		close(fd);
		if (n <= 0)
			continue;

		buf[n] = '\0';
		if (buf[n - 1] == '\n')
			buf[n - 1] = '\0';

		if (strcmp(buf, name) != 0)
			continue;

		n = snprintf(dev_node, sizeof(dev_node), "/dev/%s", node_name);
		if (n > 0 && (size_t)n < len) {
			strcpy(path, dev_node);
			ret = 0;
			break;
		}
	}

	closedir(dir);
	return ret;
}

static int vin_init(struct aic_vin *v, int dev_id,
		    enum aic_vin_type vin_type)
{
	struct aic_vin_priv *p = (struct aic_vin_priv *)v;

	p->vin_type = vin_type;
	p->video_fd = -1;
	p->sensor_fd = -1;
	p->vin_fd = -1;
#ifdef VIN_HW_DROP_MODE
	set_frame_offset(vin_type, MAX_FRAME_DROP);
#endif
	snprintf(p->video_dev, sizeof(p->video_dev), "/dev/video%d", dev_id);
	strncpy(p->sensor_dev, "/dev/v4l-subdev0", sizeof(p->sensor_dev) - 1);
	strncpy(p->vin_dev, "/dev/v4l-subdev1", sizeof(p->vin_dev) - 1);

	if (vin_type == AIC_VIN_CSI) {
		vin_find_devnode("aic_csi", p->video_dev,
				 sizeof(p->video_dev));
		vin_find_devnode("aic-csi-sd", p->vin_dev,
				 sizeof(p->vin_dev));
	}

	/* sensor subdev */
	p->sensor_fd = open(p->sensor_dev, O_RDWR);
	if (p->sensor_fd < 0) {
		loge("open sensor %s failed: %s", p->sensor_dev, strerror(errno));
		goto err;
	}

	/* VIN subdev (non-fatal: some pipelines don't expose it) */
	p->vin_fd = open(p->vin_dev, O_RDWR);
	if (p->vin_fd < 0)
		logw("open vin subdev %s failed (non-fatal): %s",
		     p->vin_dev, strerror(errno));

	/* video capture device */
	p->video_fd = open(p->video_dev, O_RDWR);
	if (p->video_fd < 0) {
		loge("open video %s failed: %s", p->video_dev, strerror(errno));
		goto err;
	}

	logi("vin capture init: dev_id=%d video=%s sensor=%s type=%s",
	     dev_id, p->video_dev, p->sensor_dev,
	     vin_type == AIC_VIN_DVP ? "DVP" :
	     vin_type == AIC_VIN_CSI ? "CSI" : "?");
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

static int vin_destroy(struct aic_vin *v)
{
	struct aic_vin_priv *p = (struct aic_vin_priv *)v;

	if (p->streaming)
		vin_stop(v);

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

static int vin_set_attr(struct aic_vin *v,
			struct aic_vin_attr *attr)
{
	struct aic_vin_priv *p = (struct aic_vin_priv *)v;
	struct v4l2_subdev_format sf;
	struct v4l2_format f;
	uint32_t v4l2_pixfmt;
	uint32_t bus_code = 0;
	int ret;

	p->buf_num = attr->buf_num;
	if (p->buf_num < AIC_VIN_BUF_NUM_MIN)
		p->buf_num = AIC_VIN_BUF_NUM_MIN;
	if (p->buf_num > AIC_VIN_BUF_NUM_MAX)
		p->buf_num = AIC_VIN_BUF_NUM_MAX;

	p->pix_fmt = attr->pix_fmt;
	p->framerate = attr->framerate;

	switch (attr->pix_fmt) {
	case MPP_FMT_NV21:
		v4l2_pixfmt = V4L2_PIX_FMT_NV21;
		p->nplanes = 2;
		break;
	case MPP_FMT_NV16:
		v4l2_pixfmt = V4L2_PIX_FMT_NV16;
		p->nplanes = 2;
		break;
	case MPP_FMT_NV61:
		v4l2_pixfmt = V4L2_PIX_FMT_NV61;
		p->nplanes = 2;
		break;
	case MPP_FMT_NV12:
	default:
		v4l2_pixfmt = V4L2_PIX_FMT_NV12;
		p->nplanes = 2;
		break;
	}

	if (p->vin_type == AIC_VIN_CSI &&
	    (attr->pix_fmt == MPP_FMT_NV16 || attr->pix_fmt == MPP_FMT_NV61))
		bus_code = MEDIA_BUS_FMT_UYVY8_1X16;

	/* ── 1. Sensor subdev format ── */
	memset(&sf, 0, sizeof(sf));
	sf.pad = 0;
	sf.which = V4L2_SUBDEV_FORMAT_ACTIVE;
	ret = ioctl(p->sensor_fd, VIDIOC_SUBDEV_G_FMT, &sf);
	if (ret < 0) {
		loge("sensor G_FMT failed: %s", strerror(errno));
		return -1;
	}

	if (bus_code)
		sf.format.code = bus_code;

	if (attr->width > 0 && attr->height > 0) {
		sf.format.width = attr->width;
		sf.format.height = attr->height;
	}

	if (ioctl(p->sensor_fd, VIDIOC_SUBDEV_S_FMT, &sf) < 0)
		logw("sensor S_FMT %dx%d code=0x%x failed, keeping current",
		     sf.format.width, sf.format.height, sf.format.code);

	/* re-read actual format */
	memset(&sf, 0, sizeof(sf));
	sf.pad = 0;
	sf.which = V4L2_SUBDEV_FORMAT_ACTIVE;
	ioctl(p->sensor_fd, VIDIOC_SUBDEV_G_FMT, &sf);

	/* sensor framerate */
	if (attr->framerate > 0) {
		struct v4l2_subdev_frame_interval fi;
		memset(&fi, 0, sizeof(fi));
		fi.pad = 0;
		ret = ioctl(p->sensor_fd, VIDIOC_SUBDEV_G_FRAME_INTERVAL, &fi);
		if (ret == 0 && fi.interval.denominator != (uint32_t)attr->framerate) {
			fi.interval.numerator = 1;
			fi.interval.denominator = attr->framerate;
			ioctl(p->sensor_fd, VIDIOC_SUBDEV_S_FRAME_INTERVAL, &fi);
		}
	}

	/* ── 2. Propagate sensor format → VIN subdev ── */
	if (p->vin_fd >= 0) {
		memset(&sf, 0, sizeof(sf));
		sf.pad = 0;
		sf.which = V4L2_SUBDEV_FORMAT_ACTIVE;
		if (ioctl(p->sensor_fd, VIDIOC_SUBDEV_G_FMT, &sf) == 0)
			ioctl(p->vin_fd, VIDIOC_SUBDEV_S_FMT, &sf);
	}

	/* ── 3. Video capture device format ── */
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
	if (f.fmt.pix_mp.num_planes)
		p->nplanes = f.fmt.pix_mp.num_planes;

	for (int i = 0; i < p->nplanes; i++) {
		p->plane_stride[i] = f.fmt.pix_mp.plane_fmt[i].bytesperline;
		p->plane_size[i] = f.fmt.pix_mp.plane_fmt[i].sizeimage;
	}

	logi("vin capture: %dx%d fmt=0x%x nplanes=%d stride=%d",
	     p->width, p->height, v4l2_pixfmt, p->nplanes, p->plane_stride[0]);
	return 0;
}

static int vin_get_attr(struct aic_vin *v,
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

static int vin_start(struct aic_vin *v)
{
	struct aic_vin_priv *p = (struct aic_vin_priv *)v;
	struct v4l2_requestbuffers req;
	struct v4l2_plane planes[3];
	struct v4l2_buffer buf;
	int type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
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

	/* 2. per-buffer: EXPBUF → QUERYBUF → mmap → QBUF */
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

		/* query buffer to get plane offsets / lengths, then mmap */
		memset(planes, 0, sizeof(planes));
		memset(&buf, 0, sizeof(buf));
		buf.type = type;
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
			p->plane_len[j] = planes[j].length;
			p->caps_bufs[i].size += planes[j].length;
		}
		p->caps_bufs[i].nplanes = p->nplanes;
		p->caps_bufs[i].width = p->width;
		p->caps_bufs[i].height = p->height;
		p->caps_bufs[i].index = i;

		/* QBUF — enqueue to driver */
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
	logi("vin capture started: %d bufs, %dx%d", p->buf_num, p->width,
	     p->height);
	return 0;

free_fds:
	for (i = 0; i < p->buf_num; i++) {
		for (j = 0; j < p->nplanes; j++) {
			if (p->caps_bufs[i].vaddr[j]) {
				munmap(p->caps_bufs[i].vaddr[j],
				       p->plane_len[j]);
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

static int vin_stop(struct aic_vin *v)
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
				       p->plane_len[j]);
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

static int vin_get_frame(struct aic_vin *v,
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
#ifndef VIN_HW_DROP_MODE
	if (p->frame_drop++ < MAX_FRAME_DROP) {
		ioctl(p->video_fd, VIDIOC_QBUF, &vb);
		return -1;
	}
#endif
	p->buf_queued[vb.index] = 0;

	memcpy(buf, &p->caps_bufs[vb.index], sizeof(*buf));
	buf->pts = mpp_get_time_us();
	buf->size = 0;
	for (int j = 0; j < p->nplanes; j++)
		buf->size += planes[j].bytesused;

	return 0;
}

static int vin_put_frame(struct aic_vin *v,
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

	p->base.init = vin_init;
	p->base.destroy = vin_destroy;
	p->base.set_attr = vin_set_attr;
	p->base.get_attr = vin_get_attr;
	p->base.start = vin_start;
	p->base.stop = vin_stop;
	p->base.get_frame = vin_get_frame;
	p->base.put_frame = vin_put_frame;

	p->video_fd = -1;
	p->sensor_fd = -1;
	p->vin_fd = -1;

	*vin = &p->base;
	return 0;
}
