// SPDX-License-Identifier: Apache-2.0
/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Matteo <duanmt@artinchip.com>
 */

#include <stdbool.h>
#include <ctype.h>

#include <linux/dma-buf.h>
#include <linux/dma-heap.h>
#include <linux/videodev2.h>
#include <linux/v4l2-subdev.h>
#include <linux/fb.h>
#include <sys/time.h>

#include <video/artinchip_fb.h>
#include <artinchip/sample_base.h>

/* Global macro and variables */

#define DIT_IBUF_NUM		3
#define DIT_OBUF_NUM		2
#define DIT_MAX_PLANE_NUM	3
#define CMA_BUF_MAX			(8 * 1024 * 1024)
#define DMA_HEAP_DEV		"/dev/dma_heap/reserved"
#define FB_DEV				"/dev/fb0"
#define VIDEO_DEV			"/dev/video0"

#define DIT_IBUF_TYPE		V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE
#define DIT_OBUF_TYPE		V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE

#define DIT_PIX_FMT(f)		f & 0xff, (f >> 8) & 0xff, (f >> 16) & 0xff, f >> 24
#define DIT_PIX_FMT_L(f)	tolower(f & 0xff), \
							tolower((f >> 8) & 0xff), \
							tolower((f >> 16) & 0xff), tolower(f >> 24)

static const char sopts[] = "I:i:O:o:c:w:h:suv";
static const struct option lopts[] = {
	{"inputformat",	  required_argument, NULL, 'I'},
	{"inputfile",	  required_argument, NULL, 'i'},
	{"outputformat",  required_argument, NULL, 'O'},
	{"outputfile",	  required_argument, NULL, 'o'},
	{"count",		  required_argument, NULL, 'c'},
	{"width",		  required_argument, NULL, 'w'},
	{"height",		  required_argument, NULL, 'h'},
	{"speed",		  no_argument,       NULL, 's'},
	{"usage",		  no_argument,       NULL, 'u'},
	{"verbose",		  required_argument, NULL, 'v'},
	{0, 0, 0, 0}
};

struct video_plane {
	int fd;
	int len;
	char *vaddr;
};

struct video_buf_info {
	u32 len;
	u32 offset;
	struct video_plane planes[DIT_MAX_PLANE_NUM];
};

struct aic_video_data {
	int w;
	int h;
	int in_fmt;   // input format
	int out_fmt;  // output format
	struct video_buf_info ibinfo[DIT_IBUF_NUM];
	struct video_buf_info obinfo[DIT_OBUF_NUM];
};

struct aic_media_dev {
	/* about DIT */
	int dit_vid_fd;

	int ifile_fd;	// in file FD
	int ofile_fd;	// out file FD

	int rotation;

	/* about DE */
	int fb_fd;
	int fb_xres;
	int fb_yres;
};

static struct aic_media_dev g_mdev = {0};
static struct aic_video_data g_vdata = {0};

static bool g_verbose = false;
static bool g_display = false;
static bool g_speed_test = false;

/* Functions */
void usage(char *program)
{
	printf("Usage: %s [options]:\n", program);
	printf("\t -I, --inputformat\tformat of input data, NV16/NV12 etc\n");
	printf("\t -i, --inputfile\tname of input file\n");
	printf("\t -O, --outputformat\tformat of output data, NV16/NV12 etc\n");
	printf("\t -o, --outputfile\tname of output file, optional\n");
	printf("\t -c, --count\t\tthe number of capture frame, optional\n");
	printf("\t -w, --width\t\tthe width of frame\n");
	printf("\t -h, --height\t\tthe height of frame\n");
	printf("\t -u, --usage\n");
	printf("\t -v, --verbose\n");
	printf("\n");
	printf("Example: %s -I yuv420p -i in.yuv -O nv12 -o out.yuv -w 640 -h 480\n", program);
}

/* Open a device file to be needed. */
int device_open(char *_fname, int _flag)
{
	s32 fd = -1;

	fd = open(_fname, _flag);
	if (fd < 0) {
		ERR("Failed to open %s errno: %d[%s]\n",
		    _fname, errno, strerror(errno));
		return -1;
	}
	return fd;
}

int dit_parse_fmt(char *str)
{
	if (strncasecmp("nv12", str, 4) == 0)
		return V4L2_PIX_FMT_NV12;
	if (strncasecmp("nv21", str, 4) == 0)
		return V4L2_PIX_FMT_NV21;
	if (strncasecmp("nv16", str, 4) == 0)
		return V4L2_PIX_FMT_NV16;
	if (strncasecmp("nv61", str, 4) == 0)
		return V4L2_PIX_FMT_NV61;
	if (strncasecmp("yuv420p", str, 7) == 0)
		return V4L2_PIX_FMT_YUV420M;
	if (strncasecmp("yuv422p", str, 7) == 0)
		return V4L2_PIX_FMT_YUV422P;

	ERR("Invalid format: %s, so use NV16\n", str);
	return V4L2_PIX_FMT_NV16;
}

u32 dit_img_size(u32 fmt, u32 width, u32 height)
{
	if ((fmt == V4L2_PIX_FMT_YUV420M) | (fmt == V4L2_PIX_FMT_NV12)
	        | (fmt == V4L2_PIX_FMT_NV21))
		return width * height * 3 / 2;
	else
		return width * height * 2;
}

bool dit_is_planar(u32 fmt)
{
	if ((fmt == V4L2_PIX_FMT_YUV420M) | (fmt == V4L2_PIX_FMT_YUV422P))
		return true;
	else
		return false;
}

u32 dit_plane_num(u32 fmt)
{
	if (dit_is_planar(fmt))
		return DIT_MAX_PLANE_NUM;
	else
		return 2;
}

int get_fb_size(void)
{
	struct fb_var_screeninfo var;

	if (ioctl(g_mdev.fb_fd, FBIOGET_VSCREENINFO, &var) < 0) {
		ERR("ioctl FBIOGET_VSCREENINFO");
		close(g_mdev.fb_fd);
		return -1;
	}
	g_mdev.fb_xres = var.xres;
	g_mdev.fb_yres = var.yres;
	printf("Framebuf size: width %d, height %d\n", g_mdev.fb_xres, g_mdev.fb_yres);
	return 0;
}

int set_ui_layer_alpha(int val)
{
	int ret = 0;
	struct aicfb_alpha_config alpha = {0};

	alpha.layer_id = 1;
	alpha.enable = 1;
	alpha.mode = 1;
	alpha.value = val;
	ret = ioctl(g_mdev.fb_fd, AICFB_UPDATE_ALPHA_CONFIG, &alpha);
	if (ret < 0)
		ERR("ioctl() failed! errno: %d[%s]\n", errno, strerror(errno));

	return ret;
}

void vidbuf_dmabuf_begin(struct aic_video_data *vdata, u32 num)
{
	int i, j;
	struct dma_buf_info fds = {0};

	if (!g_display)
		return;

	for (i = 0; i < num; i++) {
		struct video_plane *plane = vdata->obinfo[i].planes;
		for (j = 0; j < DIT_MAX_PLANE_NUM; j++, plane++) {
			if (!plane->fd)
				continue;

			fds.fd = plane->fd;
			if (ioctl(g_mdev.fb_fd, AICFB_ADD_DMABUF, &fds) < 0)
				ERR("Failed to add DMABUF for %d! %d[%s]\n",
				    plane->fd, errno, strerror(errno));
		}
	}
}

void vidbuf_dmabuf_end(struct aic_video_data *vdata, u32 num)
{
	int i, j;
	struct dma_buf_info fds = {0};

	if (!g_display)
		return;

	for (i = 0; i < num; i++) {
		struct video_plane *plane = vdata->obinfo[i].planes;
		for (j = 0; j < DIT_MAX_PLANE_NUM; j++, plane++) {
			if (!plane->fd)
				continue;

			fds.fd = plane->fd;
			if (ioctl(g_mdev.fb_fd, AICFB_RM_DMABUF, &fds) < 0)
				ERR("Failed to rm DMABUF for %d! err %d[%s]\n",
				    plane->fd, errno, strerror(errno));
		}
	}
}

int dit_fmt_set(struct aic_video_data *vdata, u32 type, u32 fmt)
{
	struct v4l2_format f = {0};

	f.type = type;
	f.fmt.pix_mp.width = vdata->w;
	f.fmt.pix_mp.height = vdata->h;
	f.fmt.pix_mp.pixelformat = fmt;

	f.fmt.pix_mp.num_planes = dit_plane_num(fmt);
	if (ioctl(g_mdev.dit_vid_fd, VIDIOC_S_FMT, &f) < 0) {
		ERR("Set %s %c%c%c%c failed! err %d[%s]\n",
			type == DIT_IBUF_TYPE ? "input" : "output",
			DIT_PIX_FMT(fmt), errno, strerror(errno));
		return -1;
	}

	return 0;
}

int dit_in_fmt_set(struct aic_video_data *vdata)
{
	return dit_fmt_set(vdata, DIT_IBUF_TYPE, vdata->in_fmt);
}

int dit_out_fmt_set(struct aic_video_data *vdata)
{
	return dit_fmt_set(vdata, DIT_OBUF_TYPE, vdata->out_fmt);
}

int dit_expbuf(u32 type, int index, u32 plane_num, struct video_buf_info *binfo)
{
	struct v4l2_exportbuffer expbuf = {0};
	int i;

	for (i = 0; i < plane_num; i++) {
		memset(&expbuf, 0, sizeof(struct v4l2_exportbuffer));
		expbuf.type = type;
		expbuf.index = index;
		expbuf.plane = i;
		if (ioctl(g_mdev.dit_vid_fd, VIDIOC_EXPBUF, &expbuf) < 0) {
			ERR("%d-%d: ioctl() failed! err %d[%s]\n",
			    i, index, errno, strerror(errno));
			return -1;
		}
		binfo->planes[i].fd = expbuf.fd;
		if (g_verbose)
			DBG("%d-%d: Export DMABUF fd %d\n", index, i, expbuf.fd);
	}

	return 0;
}

int dit_mmap(u32 type, int index, u32 plane_num, struct v4l2_plane *vplane,
			 struct video_buf_info *binfo)
{
	struct video_plane *plane = binfo->planes;
	int i, sum = 0;

	printf("%3s %-2d ", type == DIT_IBUF_TYPE ? "In" : "Out", index);
	for (i = 0; i < plane_num; i++, plane++) {
		if (!plane->fd)
			continue;

		plane->vaddr = mmap(NULL, vplane[i].length, PROT_READ | PROT_WRITE,
							MAP_SHARED, g_mdev.dit_vid_fd,
							vplane[i].m.mem_offset);
		if (plane->vaddr == MAP_FAILED) {
			ERR("%s buf %d-%d: Failed to mmap %d for file %d! %d[%s] \n",
				type == DIT_IBUF_TYPE ? "Input" : "Output",
				index, i, vplane[i].length, plane->fd, errno, strerror(errno));
			return -1;
		}
		plane->len = vplane[i].length;
		sum += plane->len;
		printf("%8d ", plane->len);
	}
	printf("\n");

	return sum;
}

int dit_request_buf(u32 type, u32 buf_num, u32 plane_num, struct video_buf_info *binfo)
{
	struct v4l2_plane planes[DIT_MAX_PLANE_NUM] = {0};
	struct v4l2_requestbuffers req = {0};
	struct v4l2_buffer buf = {0};
	int i, sum = 0, ret = 0;

	req.count  = buf_num;
	req.type   = type;
	req.memory = V4L2_MEMORY_MMAP; // Only MMAP will do alloc memory
	if (ioctl(g_mdev.dit_vid_fd, VIDIOC_REQBUFS, &req) < 0) {
		ERR("Request %dx%d %s buf failed! err %d[%s]\n",
			plane_num, buf_num, type == DIT_IBUF_TYPE ? "input" : "output",
			errno, strerror(errno));
		return -1;
	}

	printf("Buffer Plane[0] Plane[1] Plane[2]\n");
	for (i = 0; i < buf_num; i++) {
		if (dit_expbuf(type, i, plane_num, &binfo[i]) < 0)
			return -1;

		memset(&buf, 0, sizeof(struct v4l2_buffer));
		memset(planes, 0, sizeof(struct v4l2_plane) * plane_num);
		buf.type = type;
		buf.index = i;
		buf.length = plane_num;
		buf.memory = V4L2_MEMORY_DMABUF;
		buf.m.planes = planes;
		if (ioctl(g_mdev.dit_vid_fd, VIDIOC_QUERYBUF, &buf) < 0) {
			ERR("Query %dx%d %s buf failed! err %d[%s]\n",
				plane_num, buf_num, type == DIT_IBUF_TYPE ? "input" : "output",
				errno, strerror(errno));
			return -1;
		}

		ret = dit_mmap(type, i, plane_num, planes, &binfo[i]);
		if (ret < 0)
			return -1;
		sum += ret;
	}
	printf("%36sTotal: %.2f MB\n", "", (float)sum/1024/1024);

	return 0;
}

int dit_request_in_buf(void)
{
	if (dit_is_planar(g_vdata.in_fmt))
		return dit_request_buf(DIT_IBUF_TYPE, DIT_IBUF_NUM, 3, g_vdata.ibinfo);
	else
		return dit_request_buf(DIT_IBUF_TYPE, DIT_IBUF_NUM, 2, g_vdata.ibinfo);
}

int dit_request_out_buf(void)
{
	return dit_request_buf(DIT_OBUF_TYPE, DIT_OBUF_NUM, 2, g_vdata.obinfo);
}

void dit_release_buf(void)
{
	int i, j;
	struct video_plane *plane = NULL;

	for (i = 0; i < DIT_IBUF_NUM; i++) {
		for (j = 0; j < DIT_MAX_PLANE_NUM; j++) {
			plane = &g_vdata.ibinfo[i].planes[j];
			if (plane->vaddr) {
				munmap(plane->vaddr, plane->len);
				plane->vaddr = NULL;
			}
		}
	}

	for (i = 0; i < DIT_OBUF_NUM; i++) {
		for (j = 0; j < DIT_MAX_PLANE_NUM; j++) {
			plane = &g_vdata.obinfo[i].planes[j];
			if (plane->vaddr) {
				munmap(plane->vaddr, plane->len);
				plane->vaddr = NULL;
			}
		}
	}
}

int dit_queue_buf(u32 type, int index)
{
	struct v4l2_plane planes[DIT_MAX_PLANE_NUM] = {0};
	struct video_plane *dit_planes = NULL;
	struct v4l2_buffer buf = {0};
	u32 max_plane_num = 2, i;

	if ((type == DIT_IBUF_TYPE) && dit_is_planar(g_vdata.in_fmt))
		max_plane_num = DIT_MAX_PLANE_NUM;

	if (type == DIT_IBUF_TYPE)
		dit_planes = g_vdata.ibinfo[index].planes;
	else
		dit_planes = g_vdata.obinfo[index].planes;
	for (i = 0; i < max_plane_num; i++)
		planes[i].bytesused = dit_planes[i].len;

	buf.type   = type;
	buf.memory = V4L2_MEMORY_MMAP;
	buf.index  = index;
	buf.length = max_plane_num;
	buf.m.planes = planes;
	if (ioctl(g_mdev.dit_vid_fd, VIDIOC_QBUF, &buf) < 0) {
		ERR("Q buf %d failed! err %d[%s]\n", index, errno, strerror(errno));
		return -1;
	}

	return 0;
}

int dit_dequeue_buf(u32 type, int *index)
{
	struct v4l2_buffer buf = {0};
	struct v4l2_plane planes[DIT_MAX_PLANE_NUM] = {0};
	u32 max_plane_num = 2;

	if ((type == DIT_IBUF_TYPE)	&& dit_is_planar(g_vdata.in_fmt))
		max_plane_num = DIT_MAX_PLANE_NUM;

	buf.type   = type;
	buf.memory = V4L2_MEMORY_MMAP;
	buf.length = max_plane_num;
	buf.m.planes = planes;
	if (ioctl(g_mdev.dit_vid_fd, VIDIOC_DQBUF, &buf) < 0) {
		ERR("DQ buf failed! err %d[%s]\n", errno, strerror(errno));
		return -1;
	}

	*index = buf.index;
	return 0;
}

int dit_start(void)
{
	enum v4l2_buf_type type = DIT_OBUF_TYPE;

	if (ioctl(g_mdev.dit_vid_fd, VIDIOC_STREAMON, &type) < 0) {
		ERR("Streamon output failed! err %d[%s]\n", errno, strerror(errno));
		return -1;
	}

	type = DIT_IBUF_TYPE;
	if (ioctl(g_mdev.dit_vid_fd, VIDIOC_STREAMON, &type) < 0) {
		ERR("Streamon input failed! err %d[%s]\n", errno, strerror(errno));
		return -1;
	}

	return 0;
}

int dit_stop(void)
{
	enum v4l2_buf_type type = DIT_IBUF_TYPE;

	if (ioctl(g_mdev.dit_vid_fd, VIDIOC_STREAMOFF, &type) < 0) {
		ERR("Streamoff input failed! err %d[%s]\n", errno, strerror(errno));
		return -1;
	}

	type = DIT_OBUF_TYPE;
	if (ioctl(g_mdev.dit_vid_fd, VIDIOC_STREAMOFF, &type) < 0) {
		ERR("Streamoff output failed! err %d[%s]\n", errno, strerror(errno));
		return -1;
	}

	return 0;
}

int video_data_load(struct aic_video_data *vdata, int index)
{
	struct dma_buf_sync flag = {DMA_BUF_SYNC_WRITE | DMA_BUF_SYNC_END};
	struct video_plane *plane = vdata->ibinfo[index].planes;
	int ret = 0, i;

	for (i = 0; i < DIT_MAX_PLANE_NUM; i++, plane++) {
		if (!plane->vaddr)
			continue;

		ret = read(g_mdev.ifile_fd, plane->vaddr, plane->len);
		if (ret < 0) {
			ERR("%d-%d: Failed to read %d data. return %d. %d[%s]\n",
				index, i, plane->len, ret, errno, strerror(errno));
			return -1;
		}
		if (ret == 0)
			break;

		if (ioctl(plane->fd, DMA_BUF_IOCTL_SYNC, &flag) < 0)
			ERR("%d-%d: DMA sync failed! err %d[%s]\n",
				index, i, errno, strerror(errno));
	}
	return ret;
}

int video_data_save(struct aic_video_data *vdata, int index)
{
	struct dma_buf_sync flag = {DMA_BUF_SYNC_READ | DMA_BUF_SYNC_START};
	struct video_plane *plane = vdata->obinfo[index].planes;
	int ret = 0, i;

	for (i = 0; i < 2; i++, plane++) {
		if (ioctl(plane->fd, DMA_BUF_IOCTL_SYNC, &flag) < 0)
			ERR("%d-%d: DMA sync failed! err %d[%s]\n", index, i, errno, strerror(errno));

		ret = write(g_mdev.ofile_fd, plane->vaddr, plane->len);
		if (ret < 0) {
			ERR("%d-%d: Failed to write %d data. %d[%s]\n",
				index, i, plane->len, errno, strerror(errno));
			return -1;
		}
	}
	return 0;
}

#define DIT_SCALE_OFFSET	10

int video_layer_set(struct aic_video_data *vdata, int index)
{
	struct aicfb_layer_data layer = {0};
	struct video_buf_info *binfo = &vdata->obinfo[index];
	u32 video_w, video_h, fb_xres, fb_yres;

	layer.layer_id = 0;
	layer.enable = 1;

	if (g_mdev.rotation == MPP_ROTATION_90
	        || g_mdev.rotation == MPP_ROTATION_270) {
		video_w = vdata->h;
		video_h = vdata->w;
		fb_xres = g_mdev.fb_yres;
		fb_yres = g_mdev.fb_xres;
	} else {
		video_w = vdata->w;
		video_h = vdata->h;
		fb_xres = g_mdev.fb_xres;
		fb_yres = g_mdev.fb_yres;
	}

	if ((video_w < fb_xres - 2 * DIT_SCALE_OFFSET) &&
	        (video_h < fb_yres - 2 * DIT_SCALE_OFFSET)) {
		layer.scale_size.width  = video_w;
		layer.scale_size.height = video_h;
	} else {
		layer.scale_size.width  = fb_xres - 2 * DIT_SCALE_OFFSET;
		layer.scale_size.height = fb_yres - 2 * DIT_SCALE_OFFSET;
	}

	layer.pos.x = DIT_SCALE_OFFSET;
	layer.pos.y = DIT_SCALE_OFFSET;
	layer.buf.size.width  = video_w;
	layer.buf.size.height = video_h;
	if (g_vdata.out_fmt == V4L2_PIX_FMT_NV16)
		layer.buf.format = MPP_FMT_NV16;
	else
		layer.buf.format = MPP_FMT_NV12;

	layer.buf.buf_type = MPP_DMA_BUF_FD;
	layer.buf.fd[0] = binfo->planes[0].fd;
	layer.buf.fd[1] = binfo->planes[1].fd;
	layer.buf.stride[0] = video_w;
	layer.buf.stride[1] = video_w;

	if (ioctl(g_mdev.fb_fd, AICFB_UPDATE_LAYER_CONFIG, &layer) < 0) {
		ERR("ioctl() failed! err %d[%s]\n", errno, strerror(errno));
		return -1;
	}

	return 0;
}

int video_layer_disable(void)
{
	struct aicfb_layer_data layer = {0};

	if (!g_display)
		return 0;

	layer.layer_id = 0;
	if (ioctl(g_mdev.fb_fd, AICFB_UPDATE_LAYER_CONFIG, &layer) < 0) {
		ERR("ioctl() failed! err %d[%s]\n", errno, strerror(errno));
		return -1;
	}
	return 0;
}

int dit_capture(u32 cnt)
{
	double in_diff = 0.0, dit_diff = 0.0, out_diff = 0.0;
	struct timeval begin, now, perf_begin;
	int i, index = 0, ret = 0, in_cnt = 0, out_cnt = 0;

	if (!cnt)
		cnt = 0x7ffffff0;
	else
		printf("Will process %d frames\n", cnt);

	gettimeofday(&begin, NULL);
	if (dit_start() < 0)
		return -1;

	for (i = 1; i < cnt + 1; i++) {
		if (g_verbose)
			DBG("%d. Wait DQ out buf ...\n", i);

		/* 1. Wait and DQ the out buf */
		if (dit_dequeue_buf(DIT_OBUF_TYPE, &index) < 0)
			return -1;

		if (g_verbose)
			DBG("%d. Get the out buf %d\n", i, index);

		/* 2. Process the out buf */
		gettimeofday(&perf_begin, NULL);
		if (g_display) {
			if (video_layer_set(&g_vdata, index) < 0)
				return -1;
		} else {
			if (!g_speed_test && video_data_save(&g_vdata, index))
				return -1;
		}
		gettimeofday(&now, NULL);
		out_cnt++;
		out_diff += timeval_diff(&perf_begin, &now);

		if (g_verbose)
			DBG("%d. Q the out buf %d\n", i, index);
		dit_queue_buf(DIT_OBUF_TYPE, index);

		if (i == 1)
			continue;

		if (g_verbose)
			DBG("%d. Wait DQ in buf ...\n", i);

		if (dit_dequeue_buf(DIT_IBUF_TYPE, &index) < 0)
			return -1;

		gettimeofday(&perf_begin, NULL);
		if (!g_speed_test) {
			/* 3. Load the follow input data */
			ret = video_data_load(&g_vdata, index);
			if (ret < 0)
				return ret;
			if (ret == 0)
				break;
		}
		gettimeofday(&now, NULL);
		in_cnt++;
		in_diff += timeval_diff(&perf_begin, &now);

		if (g_verbose)
			DBG("%d. Q the in buf %d\n", i, index);

		if (out_cnt && (out_cnt % 1000 == 0)) {
			gettimeofday(&now, NULL);
			show_fps("DIT", &begin, &now, 1000);

			dit_diff = timeval_diff(&begin, &now) - in_diff - out_diff;
			printf("\tIn: %.1f ms, DIT: %.1f ms, Out: %.1f ms\n",
				   in_diff * 1000 / in_cnt, dit_diff, out_diff);
			in_diff = dit_diff = out_diff = 0.0;
			in_cnt = 0;
			gettimeofday(&begin, NULL);

			if (g_speed_test && (out_cnt >= 3000))
				break;
		}

		dit_queue_buf(DIT_IBUF_TYPE, index);
	}
	gettimeofday(&now, NULL);
	out_cnt = out_cnt % 1000;
	show_fps("DIT", &begin, &now, out_cnt);

	dit_diff = timeval_diff(&begin, &now) - in_diff - out_diff;
	printf("\tIn(%d): %.1f ms, Out(%d): %.1f ms, DIT: %.1f ms?\n",
		   in_cnt, in_diff * 1000 / in_cnt,
		   out_cnt, out_diff * 1000 / out_cnt, dit_diff * 1000 / out_cnt);

	return 0;
}

int media_dev_open(char *ifile, char *ofile)
{
	g_mdev.ifile_fd = device_open(ifile, O_RDONLY);
	if (g_mdev.ifile_fd < 0)
		return -1;

	g_mdev.ofile_fd = device_open(ofile, O_CREAT | O_WRONLY | O_TRUNC);
	if (g_mdev.ofile_fd < 0)
		return -1;

	g_mdev.dit_vid_fd = device_open(VIDEO_DEV, O_RDWR);
	if (g_mdev.dit_vid_fd < 0)
		return -1;

	if (g_display) {
		g_mdev.fb_fd = device_open(FB_DEV, O_RDWR);
		if (g_mdev.fb_fd < 0)
			return -1;
	}

	return 0;
}

void media_dev_close(void)
{
	if (g_mdev.ifile_fd > 0)
		close(g_mdev.ifile_fd);
	if (g_mdev.ofile_fd > 0)
		close(g_mdev.ofile_fd);
	if (g_mdev.dit_vid_fd > 0)
		close(g_mdev.dit_vid_fd);
	if (g_display && g_mdev.fb_fd > 0)
		close(g_mdev.fb_fd);
}

int mkdir_output(char *folder)
{
	if (access(folder, F_OK | X_OK) == 0)
		return 0;

	if (mkdir(folder, 0755) == 0) {
		printf("Create %s\n", folder);
		return 0;
	} else {
		ERR("Failed to create %s\n", folder);
		return -1;
	}
}

void gen_out_filename(char *ofile, char *ifile, u32 size)
{
	char *suffix = strrchr(ifile, '.');
	char *parent = strrchr(ifile, '/');
	char ifile_name[128] = "";
	struct tm *tm_info = NULL;
	char time_str[32] = "";
	time_t now = 0;

	if (!suffix)
		return;

	if (mkdir_output("output"))
		return;

	if (parent)
		strncpy(ifile_name, parent + 1, suffix - parent - 1);
	else
		strncpy(ifile_name, ifile, suffix - ifile);

	time(&now);
	tm_info = localtime(&now);
	if (strftime(time_str, size, "%Y%m%d_%H%M%S", tm_info) == 0)
		return;

	snprintf(ofile, size, "output/%s_to_%c%c%c%c_%s.yuv",
			 ifile_name, DIT_PIX_FMT_L(g_vdata.out_fmt), time_str);
}

int main(int argc, char **argv)
{
	int c, i, frame_cnt = 0, ret = -1;
	char ifile[128] = "";
	char ofile[128] = "";

	g_vdata.w = 640;
	g_vdata.h = 480;
	g_vdata.in_fmt = V4L2_PIX_FMT_NV16;
	g_vdata.out_fmt = V4L2_PIX_FMT_NV16;
	while ((c = getopt_long(argc, argv, sopts, lopts, NULL)) != -1) {
		switch (c) {
		case 'I':
			g_vdata.in_fmt = dit_parse_fmt(optarg);
			break;
		case 'i':
			strncpy(ifile, optarg, 128);
			break;
		case 'O':
			g_vdata.out_fmt = dit_parse_fmt(optarg);
			break;
		case 'o':
			strncpy(ofile, optarg, 128);
			break;
		case 'c':
			frame_cnt = str2int(optarg);
			break;
		case 'w':
			g_vdata.w = str2int(optarg);
			break;
		case 'h':
			g_vdata.h = str2int(optarg);
			break;
		case 's':
			g_speed_test = true;
			break;
		case 'u':
			usage(argv[0]);
			return 0;
		case 'v':
			g_verbose = 1;
			break;
		default:
			break;
		}
	}

	if ((strlen(ifile) > 0) && !strlen(ofile))
		gen_out_filename(ofile, ifile, 128);

	if (!strlen(ifile) || !strlen(ofile)) {
		ERR("Must given the input & output filename\n");
		return -1;
	}

	if (media_dev_open(ifile, ofile) < 0)
		goto end;

	printf("Input file : %s\n", ifile);
	printf("Output file: %s\n", ofile);
	printf("DIT format : %c%c%c%c -> %c%c%c%c, %d x %d\n",
		   DIT_PIX_FMT(g_vdata.in_fmt), DIT_PIX_FMT(g_vdata.out_fmt),
		   g_vdata.w, g_vdata.h);
	printf("--------------------------------------------------------\n");

	if (g_display) {
		if (get_fb_size() < 0)
			goto end;

		if (set_ui_layer_alpha(15) < 0)
			goto end;
	}

	if (dit_in_fmt_set(&g_vdata) < 0)
		goto end;

	if (dit_out_fmt_set(&g_vdata) < 0)
		goto end;

	if (dit_request_in_buf() < 0)
		goto end;

	if (dit_request_out_buf() < 0)
		goto end;

	vidbuf_dmabuf_begin(&g_vdata, DIT_OBUF_NUM);

	for (i = 0; i < DIT_IBUF_NUM; i++) {
		ret = video_data_load(&g_vdata, i);
		if (ret <= 0)
			goto end;

		ret = dit_queue_buf(DIT_IBUF_TYPE, i);
		if (ret < 0)
			goto end;
	}

	ret = -1;
	for (i = 0; i < DIT_OBUF_NUM; i++) {
		if (dit_queue_buf(DIT_OBUF_TYPE, i) < 0)
			goto end;
	}

	ret = dit_capture(frame_cnt);

	dit_stop();

end:
	vidbuf_dmabuf_end(&g_vdata, DIT_OBUF_NUM);
	dit_release_buf();
	video_layer_disable();
	media_dev_close();
	return ret;
}
