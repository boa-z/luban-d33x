// SPDX-License-Identifier: Apache-2.0
/*
 * Copyright (C) 2025-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>

#include <linux/dma-buf.h>
#include <linux/videodev2.h>
#include <linux/v4l2-subdev.h>

#include <drm/drm_fourcc.h>
#include <video/artinchip_fb.h>
#include <artinchip/sample_base.h>

#include "test_vin.h"

/*
 * Resolve a VIN buffer index. Kept outside the SUPPORT_DIT block: test_vin.c
 * uses it on the plain capture/display path as well, so it has to exist even
 * when the DIT support is compiled out (USE_DIT=no).
 */
struct video_buf_info *vin_buf_resolve(struct aic_video_data *vdata, u32 index)
{
	if (index >= DIT_OUT_BASE) {
		if (index - DIT_OUT_BASE >= DIT_OUT_BUF_NUM)
			return NULL;

		return &vdata->dit.binfo[index - DIT_OUT_BASE];
	}

	return &vdata->binfo[index];
}

#ifdef SUPPORT_DIT

#define DIT_IBUF_TYPE		V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE
#define DIT_OBUF_TYPE		V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE

#define DIT_NODE_NAME		"aic-dit"

#define DIT_POLL_MS		5
#define DIT_FB_PLANE_MAX	4

int dit_find_node(char *name, int len)
{
	char path[128], buf[64];
	int i, fd;
	ssize_t n;

	for (i = 0; i < 64; i++) {
		snprintf(path, sizeof(path), "/sys/class/video4linux/video%d/name", i);
		fd = open(path, O_RDONLY);
		if (fd < 0)
			continue;

		n = read(fd, buf, sizeof(buf) - 1);
		close(fd);
		if (n <= 0)
			continue;

		buf[n] = '\0';
		buf[strcspn(buf, "\n")] = '\0';
		if (!strncmp(buf, DIT_NODE_NAME, sizeof(buf) - 1)) {
			snprintf(name, len, "/dev/video%d", i);
			if (g_verbose)
				DBG("Find DIT node: %s\n", name);
			return 0;
		}
	}

	ERR("Cannot find any video node named \"%s\"\n", DIT_NODE_NAME);
	return -1;
}

static int dit_s_fmt(struct aic_video_data *vdata, u32 type, u32 fmt, u32 field)
{
	struct v4l2_format f = {0};

	f.type = type;
	f.fmt.pix_mp.width = vdata->w;
	f.fmt.pix_mp.height = vdata->h;
	f.fmt.pix_mp.pixelformat = fmt;
	f.fmt.pix_mp.num_planes = vdata->plane_num;

	f.fmt.pix_mp.field = field;

	if (ioctl(vdata->dit.vid_fd, VIDIOC_S_FMT, &f) < 0) {
		ERR("DIT: Failed to set format type %d, fmt %#x, err %d[%s]\n",
			type, fmt, errno, strerror(errno));
		return -1;
	}

	return 0;
}

static int dit_reqbufs(struct aic_video_data *vdata, u32 type, u32 count, u32 memory)
{
	struct v4l2_requestbuffers req = {0};

	req.count = count;
	req.type = type;
	req.memory = memory;
	if (ioctl(vdata->dit.vid_fd, VIDIOC_REQBUFS, &req) < 0) {
		ERR("DIT: REQBUFS type %d count %d failed! err %d[%s]\n",
			type, count, errno, strerror(errno));
		return -1;
	}

	return 0;
}

static int dit_queue_in_buf(struct aic_video_data *vdata, int index)
{
	struct video_buf_info *bi = &vdata->binfo[index];
	struct v4l2_plane planes[VIN_PLANE_NUM] = {0};
	struct v4l2_buffer buf = {0};
	u32 i;

	if (g_verbose)
		DBG("DIT: Q in  Buf%d\n", index);

	buf.type = DIT_IBUF_TYPE;
	buf.memory = V4L2_MEMORY_DMABUF;
	buf.index = index;
	buf.length = vdata->plane_num;
	buf.m.planes = planes;
	for (i = 0; i < vdata->plane_num; i++) {
		planes[i].m.fd = bi->planes[i].fd;
		planes[i].length = bi->planes[i].len;
	}

	if (ioctl(vdata->dit.vid_fd, VIDIOC_QBUF, &buf) < 0) {
		ERR("DIT: Q in Buf%d failed! err %d[%s]\n", index, errno, strerror(errno));
		return -1;
	}

	return 0;
}

static int dit_queue_out_buf(struct aic_video_data *vdata, int index)
{
	struct v4l2_plane planes[VIN_PLANE_NUM] = {0};
	struct v4l2_buffer buf = {0};

	if (g_verbose)
		DBG("DIT: Q out Buf%d\n", index);

	buf.type = DIT_OBUF_TYPE;
	buf.memory = V4L2_MEMORY_MMAP;
	buf.index = index;
	buf.length = vdata->plane_num;
	buf.m.planes = planes;

	if (ioctl(vdata->dit.vid_fd, VIDIOC_QBUF, &buf) < 0) {
		ERR("DIT: Q out Buf%d failed! err %d[%s]\n", index, errno, strerror(errno));
		return -1;
	}

	return 0;
}

static int dit_dequeue_buf(struct aic_video_data *vdata, u32 type, int *index)
{
	struct v4l2_plane planes[VIN_PLANE_NUM] = {0};
	struct v4l2_buffer buf = {0};

	buf.type = type;
	buf.memory = (type == DIT_IBUF_TYPE) ? V4L2_MEMORY_DMABUF : V4L2_MEMORY_MMAP;
	buf.length = vdata->plane_num;
	buf.m.planes = planes;
	if (ioctl(vdata->dit.vid_fd, VIDIOC_DQBUF, &buf) < 0) {
		ERR("DIT: DQ type %d failed! err %d[%s]\n", type, errno, strerror(errno));
		return -1;
	}

	*index = buf.index;
	return 0;
}

static int dit_poll(struct aic_video_data *vdata, short events, int timeout_ms)
{
	struct pollfd pfd = {.fd = vdata->dit.vid_fd, .events = events};
	int ret;

	ret = poll(&pfd, 1, timeout_ms);
	if (ret < 0 && errno != EINTR)
		ERR("DIT: poll failed! err %d[%s]\n", errno, strerror(errno));

	return ret;
}

static int vin_poll(int dev_id, int timeout_ms)
{
	struct pollfd pfd = {.fd = g_mdev.video_fd[dev_id], .events = POLLIN};
	int ret;

	ret = poll(&pfd, 1, timeout_ms);
	if (ret < 0 && errno != EINTR)
		ERR("Dev%d: poll VIN failed! err %d[%s]\n", dev_id, errno, strerror(errno));

	return ret;
}

static int dit_out_buf_alloc(struct aic_video_data *vdata)
{
	struct aic_fb_info *fb_info = &g_mdev.fb_info;
	struct v4l2_plane planes[VIN_PLANE_NUM] = {0};
	struct v4l2_buffer buf = {0};
	u32 handles[DIT_FB_PLANE_MAX] = {0};
	u32 pitches[DIT_FB_PLANE_MAX] = {0};
	u32 offsets[DIT_FB_PLANE_MAX] = {0};
	struct video_buf_info *bi;
	struct v4l2_exportbuffer expbuf = {0};
	int i, j, ret = 0;

	if (dit_reqbufs(vdata, DIT_OBUF_TYPE, DIT_OUT_BUF_NUM, V4L2_MEMORY_MMAP) < 0)
		return -1;

	for (i = 0; i < DIT_OUT_BUF_NUM; i++) {
		bi = &vdata->dit.binfo[i];

		for (j = 0; j < vdata->plane_num; j++) {
			memset(&expbuf, 0, sizeof(expbuf));
			expbuf.type = DIT_OBUF_TYPE;
			expbuf.index = i;
			expbuf.plane = j;
			if (ioctl(vdata->dit.vid_fd, VIDIOC_EXPBUF, &expbuf) < 0) {
				ERR("DIT: Failed to export out buf %d-%d! err %d[%s]\n",
					i, j, errno, strerror(errno));
				return -1;
			}
			bi->planes[j].fd = expbuf.fd;
		}

		memset(&buf, 0, sizeof(buf));
		memset(planes, 0, sizeof(planes));
		buf.type = DIT_OBUF_TYPE;
		buf.memory = V4L2_MEMORY_MMAP;
		buf.index = i;
		buf.length = vdata->plane_num;
		buf.m.planes = planes;
		if (ioctl(vdata->dit.vid_fd, VIDIOC_QUERYBUF, &buf) < 0) {
			ERR("DIT: Failed to query out buf %d! err %d[%s]\n", i, errno, strerror(errno));
			return -1;
		}

		for (j = 0; j < vdata->plane_num; j++) {
			struct video_plane *plane = &bi->planes[j];

			plane->vaddr = mmap(NULL, planes[j].length, PROT_READ | PROT_WRITE,
					    MAP_SHARED, vdata->dit.vid_fd, planes[j].m.mem_offset);
			if (plane->vaddr == MAP_FAILED) {
				ERR("DIT: Failed to mmap out buf %d-%d! err %d[%s]\n",
					i, j, errno, strerror(errno));
				return -1;
			}
			plane->len = planes[j].length;
			bi->len += plane->len;
		}

		if (g_mdev.out_to_file)
			continue;

		handles[0] = 0;
		if (drmPrimeFDToHandle(g_mdev.fb_fd, bi->planes[0].fd, &handles[0])) {
			ERR("DIT: Failed to get DRM handle of out buf %d\n", i);
			return -1;
		}
		pitches[0] = vdata->dit.pitch[0];
		if (drm_need_uv_data(fb_info->fmt)) {
			handles[1] = 0;
			if (drmPrimeFDToHandle(g_mdev.fb_fd, bi->planes[1].fd, &handles[1])) {
				ERR("DIT: Failed to get DRM handle of out buf %d plane1\n", i);
				return -1;
			}
			pitches[1] = vdata->dit.pitch[1];
		}

		pthread_mutex_lock(&g_mdev.fb_lock);
		ret = drmModeAddFB2(g_mdev.fb_fd, vdata->w, vdata->h, fb_info->fmt,
				    handles, pitches, offsets, &bi->id, 0);
		pthread_mutex_unlock(&g_mdev.fb_lock);
		if (ret) {
			ERR("DIT: Failed to add FB for out buf %d! err %d[%s]\n",
				i, errno, strerror(errno));
			return -1;
		}

		bi->planes[0].handle = handles[0];
		bi->planes[1].handle = handles[1];
	}

	return 0;
}

static void dit_out_buf_free(struct aic_video_data *vdata)
{
	struct video_buf_info *bi;
	int i, j;

	for (i = 0; i < DIT_OUT_BUF_NUM; i++) {
		bi = &vdata->dit.binfo[i];
		for (j = 0; j < vdata->plane_num; j++) {
			struct video_plane *plane = &bi->planes[j];

			if (plane->vaddr && plane->vaddr != MAP_FAILED)
				munmap(plane->vaddr, plane->len);
			plane->vaddr = NULL;

			if (plane->handle)
				drmCloseBufferHandle(g_mdev.fb_fd, plane->handle);
			plane->handle = 0;

			if (plane->fd > 0)
				close(plane->fd);
			plane->fd = -1;
		}

		if (bi->id && !g_mdev.out_to_file) {
			pthread_mutex_lock(&g_mdev.fb_lock);
			drmModeRmFB(g_mdev.fb_fd, bi->id);
			pthread_mutex_unlock(&g_mdev.fb_lock);
		}
		bi->id = 0;
	}
}

int dit_init(struct aic_video_data *vdata)
{
	int i;

	vdata->dit.vid_fd = device_open(g_mdev.dit_node, O_RDWR);
	if (vdata->dit.vid_fd < 0) {
		ERR("DIT: Failed to open %s\n", g_mdev.dit_node);
		return -1;
	}

	vdata->dit.in_fmt = vdata->fmt;
	vdata->dit.out_fmt = vdata->fmt;
	vdata->dit.pitch[0] = vdata->w;
	vdata->dit.pitch[1] = vdata->w;
	vdata->dit.inflight = 0;
	vdata->dit.streaming = false;

	if (vdata->pitch[0] != vdata->w) {
		ERR("DIT: VIN stride %u != width %u, must be 16-pixel aligned\n",
		    vdata->pitch[0], vdata->w);
		return -1;
	}

	if (dit_s_fmt(vdata, DIT_IBUF_TYPE, vdata->dit.in_fmt, V4L2_FIELD_INTERLACED) < 0)
		return -1;
	if (dit_s_fmt(vdata, DIT_OBUF_TYPE, vdata->dit.out_fmt, V4L2_FIELD_NONE) < 0)
		return -1;

	if (dit_reqbufs(vdata, DIT_IBUF_TYPE, VIN_IN_BUF_NUM, V4L2_MEMORY_DMABUF) < 0)
		return -1;

	if (dit_out_buf_alloc(vdata) < 0)
		return -1;

	for (i = 0; i < DIT_OUT_BUF_NUM; i++) {
		if (dit_queue_out_buf(vdata, i) < 0)
			return -1;
	}

	if (g_verbose)
		DBG("DIT: init done, in %dx%d %#x -> out %#x, pool A %d, pool B %d\n",
		    vdata->w, vdata->h, vdata->dit.in_fmt, vdata->dit.out_fmt,
		    VIN_IN_BUF_NUM, DIT_OUT_BUF_NUM);

	return 0;
}

static int dit_start(struct aic_video_data *vdata)
{
	enum v4l2_buf_type type;

	type = DIT_OBUF_TYPE;
	if (ioctl(vdata->dit.vid_fd, VIDIOC_STREAMON, &type) < 0) {
		ERR("DIT: STREAMON out failed! err %d[%s]\n", errno, strerror(errno));
		return -1;
	}

	type = DIT_IBUF_TYPE;
	if (ioctl(vdata->dit.vid_fd, VIDIOC_STREAMON, &type) < 0) {
		ERR("DIT: STREAMON in failed! err %d[%s]\n", errno, strerror(errno));
		type = DIT_OBUF_TYPE;
		ioctl(vdata->dit.vid_fd, VIDIOC_STREAMOFF, &type);
		return -1;
	}

	return 0;
}

static void dit_stop(struct aic_video_data *vdata)
{
	enum v4l2_buf_type type = DIT_IBUF_TYPE;

	ioctl(vdata->dit.vid_fd, VIDIOC_STREAMOFF, &type);
	type = DIT_OBUF_TYPE;
	ioctl(vdata->dit.vid_fd, VIDIOC_STREAMOFF, &type);

	vdata->dit.streaming = false;
}

void dit_release(struct aic_video_data *vdata)
{
	dit_stop(vdata);
	dit_reqbufs(vdata, DIT_IBUF_TYPE, 0, V4L2_MEMORY_DMABUF);
	dit_reqbufs(vdata, DIT_OBUF_TYPE, 0, V4L2_MEMORY_MMAP);
	dit_out_buf_free(vdata);

	if (vdata->dit.vid_fd > 0)
		close(vdata->dit.vid_fd);
	vdata->dit.vid_fd = -1;
}

/*
 * Run one DIT conversion step: while priming, feed VIN frames into the DIT
 * input pool; once streaming, de-interlace/convert one frame, hand it out for
 * display or save, recycle the input buffer and top up the pool.
 */
int dit_convert_step(struct aic_video_data *vdata, int dev_id)
{
	int idx, produced = 0;

	if (!vdata->dit.streaming) {

		if (vin_dequeue_buf(&idx, dev_id) < 0)
			return -1;
		if (dit_queue_in_buf(vdata, idx) < 0)
			return -1;
		vdata->dit.inflight++;

		if (vdata->dit.inflight < DIT_PRIME_IN_NUM)
			return 0;

		if (dit_start(vdata) < 0)
			return -1;
		vdata->dit.streaming = true;

		if (g_verbose)
			DBG("DIT: primed %d bufs, stream on\n", vdata->dit.inflight);
		return 0;
	}

	if (dit_poll(vdata, POLLIN, DIT_POLL_MS) > 0) {
		if (dit_dequeue_buf(vdata, DIT_OBUF_TYPE, &idx) < 0)
			return -1;
		vdata->dit.cnt++;

		if (g_mdev.out_to_file) {
			if (video_data_save(vdata, DIT_OUT_BASE + idx, dev_id) < 0)
				return -1;

			if (dit_queue_out_buf(vdata, idx) < 0)
				return -1;
		} else {

			if (video_data_display(vdata, DIT_OUT_BASE + idx, dev_id, true) < 0)
				return -1;
		}
		produced = 1;
	}

	if (dit_poll(vdata, POLLOUT | POLLWRNORM, 0) > 0) {
		if (dit_dequeue_buf(vdata, DIT_IBUF_TYPE, &idx) < 0)
			return -1;
		if (vdata->dit.inflight)
			vdata->dit.inflight--;

		if (g_verbose)
			DBG("DIT: recycle in Buf%d\n", idx);

		if (vin_queue_buf(idx, dev_id) < 0)
			return -1;
	}

	/* Recycle only when VIN has a new frame to dequeue; otherwise DQBUF
	 * would block this loop when no frame is ready.
	 */
	if (vdata->dit.inflight < DIT_IN_MAX_INFLIGHT && vin_poll(dev_id, 0) > 0) {
		if (vin_dequeue_buf(&idx, dev_id) < 0)
			return -1;
		if (dit_queue_in_buf(vdata, idx) < 0)
			return -1;
		vdata->dit.inflight++;
	}

	return produced;
}

int vin_render_return_buf(struct aic_video_data *vdata, u32 index, int dev_id)
{
	if (index >= DIT_OUT_BASE)
		return dit_queue_out_buf(vdata, index - DIT_OUT_BASE);

	return vin_queue_buf(index, dev_id);
}

#endif
