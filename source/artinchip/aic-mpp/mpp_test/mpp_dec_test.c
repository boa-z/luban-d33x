/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <qi.xu@artinchip.com>
 *  Desc: video decode demo
 */

#define LOG_TAG "dec_test"

#include <stdio.h>
#include <unistd.h>
#include <malloc.h>
#include <pthread.h>
#include <errno.h>
#include <dirent.h>
#include <time.h>

#include <linux/types.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <string.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <semaphore.h>
#include <sys/ioctl.h>
#include <linux/fb.h>

#include <video/artinchip_fb.h>
#include <linux/dma-buf.h>
#include <linux/dma-heap.h>

#include "dma_allocator.h"
#include "bit_stream_parser.h"
#include "mpp_decoder.h"
#include "mpp_encoder.h"
#include "mpp_log.h"
#ifdef MIDDLEWARE
#include "aic_render.h"
#endif

#define FRAME_BUF_NUM		(18)
#define MAX_TEST_FILE           (256)
#define SCREEN_WIDTH            1024
#define SCREEN_HEIGHT           600
/* print fps statistics every 1 second */
#define FPS_INTERVAL_US		1000000
#define MPP_CODEC_VIDEO_DECODER_UNKOWN -1
#define MAX_ES_FRAME    (8192)
#define MJPEG_READ_CHUNK (256 * 1024)
#define MJPEG_FRAME_MAX  (4 * 1024 * 1024)
/* H264 feeds one packet per slice and the hardware reads it from this pool,
 * so it has to be larger than MAX_SLICE_LEN (bit_stream_parser.c).  It is DMA
 * memory shared with the frame buffers, keep it as small as that allows */
#define H264_BS_BUF_SIZE (1024 * 1024)

const char *dev_fb0 = "/dev/fb0";

struct frame_info {
	int fd[3];		// dma-buf fd
	int fd_num;		// number of dma-buf
	int used;		// if the dma-buf of this frame add to de drive
};

struct dec_ctx {
	struct mpp_decoder  *decoder;
	struct frame_info frame_info[FRAME_BUF_NUM];	//

	volatile int stream_eos;
	volatile int render_eos;
	volatile int dec_err;
	int cmp_data_err;
	size_t cmp_frame_size;		/* reference bytes consumed per frame */

	char file_input[MAX_TEST_FILE][1024];	// test file name
	char yuv_dir[1024];			// reference yuv directory (-y)
	int file_num;				// test file number
	int dir_test;				// set when -t is used
	int loop_num;
	int output_format;
	int query_rgb;
	int cmp_en;
	int cmp_tol;			/* max abs diff treated as equal */
	int cmp_frames;			/* frames compared against the reference */
	int cmp_bad_frames;		/* frames with a difference */
	int cmp_stop;			/* reference exhausted */
	int display_en;
	int save_data;
	int input_by_frame;			// 0: by slice (default), 1: by frame
	int drop_b_frame;			// 1: drop non-reference B-frames
	int rot_flip_flag;
	FILE* fp_yuv;				// compare yuv
	FILE* fp_save;				// hw decode save yuv
	FILE* fp_result;			// test result (pass/fail)
	/* last run, filled by render_thread before it exits */
	int fps_frames;				// frames delivered
	long long fps_time_us;			// wall time of those frames
	long long decode_us;			// mpp_decoder_decode() time
	long long decode_frames;		// decoded frames
	long heap_base_kb;			// MPP heap usage before decoder create
	long heap_peak_kb;			// peak MPP heap usage during decode
	long heap_end_kb;			// MPP heap usage after decoder destroy
	long rss_base_kb;			// process RSS before decoder create
	long rss_end_kb;			// process RSS after decoder destroy
	long rss_hwm_kb;			// process peak RSS
};

static int parse_rotation(char *str)
{
	if (strncmp(str, "90", 2) == 0)  return MPP_ROTATION_90;
	if (strncmp(str, "180", 3) == 0) return MPP_ROTATION_180;
	if (strncmp(str, "270", 3) == 0) return MPP_ROTATION_270;
	return MPP_ROTATION_0;
}

static int detect_type_by_ext(const char *filename)
{
	char *ext = strrchr(filename, '.');
	if (!ext)
		return -1;

	if (!strncmp(ext, ".h264", 5) || !strncmp(ext, ".264", 4))
		return MPP_CODEC_VIDEO_DECODER_H264;
	if (!strncmp(ext, ".jpg", 4) || !strncmp(ext, ".jpeg", 5)
		 || !strncmp(ext, ".mjpeg", 6))
		return MPP_CODEC_VIDEO_DECODER_MJPEG;
	if (!strncmp(ext, ".png", 4))
		return MPP_CODEC_VIDEO_DECODER_PNG;
	if (!strncmp(ext, ".m1v", 4) || !strncmp(ext, ".m2v", 4))
		return MPP_CODEC_VIDEO_DECODER_MPEG12;
	if (!strncmp(ext, ".m4v", 4) || !strncmp(ext, ".mp4v", 5))
		return MPP_CODEC_VIDEO_DECODER_MPEG4;

	return MPP_CODEC_VIDEO_DECODER_UNKOWN;
}

static int query_rgb_support(const char *filename)
{
	int dec_type = detect_type_by_ext(filename);
	int rgb_support = 0;

	if (dec_type == MPP_CODEC_VIDEO_DECODER_UNKOWN) {
		printf("unsupported file type, "
		       "try .h264/.264/.jpg/.png/.m1v/.m2v/.m4v\n");
		return -1;
	}

	struct mpp_decoder *dec = mpp_decoder_create(dec_type);
	if (!dec) {
		printf("create decoder failed, type: %d\n", dec_type);
		return -1;
	}

	struct decode_config config = {0};
	config.bitstream_buffer_size = 1024 * 1024;
	config.extra_frame_num = 0;
	config.packet_count = 1;
	config.pix_fmt = MPP_FMT_YUV420P;

	if (mpp_decoder_init(dec, &config)) {
		printf("init decoder failed\n");
		mpp_decoder_destory(dec);
		return -1;
	}

	mpp_decoder_control(dec, MPP_DEC_GET_RGB_SUPPORT, &rgb_support);
	printf("RGB output support: %s\n", rgb_support ? "yes" : "no");

	mpp_decoder_destory(dec);
	return 0;
}

static void print_help(const char* prog)
{
	printf("name: %s\n", prog);
	printf("Compile time: %s\n", __TIME__);
	printf("Usage: mpp_test [options]:\n"
		"\t-i                             input stream file name\n"
		"\t-t                             directory of test files\n"
		"\t-d                             enable display error picture\n"
		"\t-c                             compare decoded frames with reference yuv\n"
		"\t-y                             reference yuv directory (for -c)\n"
		"\t-e                             max abs diff treated as equal (default 1)\n"
		"\t-f                             output pixel format\n"
		"\t-r                             enable clockwise rotate(0/90/180/270)\n"
		"\t-p                             enable clockwise flip(h/v)\n"
		"\t-l                             loop number\n"
		"\t-s                             save output data\n"
		"\t-m                             input mode: 0-slice(default), 1-frame\n"
		"\t-b                             drop non-reference B-frames\n"
		"\t-g                             query RGB output support (no decode)\n"
		"\t-h                             help\n\n"
		"Example1(test single file): mpp_test -i test.264\n"
		"Example2(test some files) : mpp_test -t /usr/data/\n"
		"Example3(shared yuv dir)  : mpp_test -t /usr/data/ -c -y /usr/refs/\n");
}

static long long get_now_us(void)
{
    struct timespec ts = {0};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000ll + ts.tv_nsec / 1000;
}

/* MPP heap usage in KB; debugfs counts 4 KB units.  -1 if unavailable. */
static long mpp_heap_used_kb(void)
{
	FILE *fp = fopen("/sys/kernel/debug/mpp/used", "r");
	char buf[64] = {0};
	char *end = NULL;
	long long units = -1;

	if (!fp)
		return -1;
	if (!fgets(buf, sizeof(buf), fp)) {
		fclose(fp);
		return -1;
	}
	fclose(fp);

	units = strtoll(buf, &end, 10);
	if (end == buf || units < 0)
		return -1;
	return (long)(units * 4);
}

static void sample_heap(struct dec_ctx *data)
{
	long kb = mpp_heap_used_kb();

	if (kb > data->heap_peak_kb)
		data->heap_peak_kb = kb;
}

/* Read a KB field (VmRSS/VmHWM) from /proc/self/status; -1 if unavailable. */
static long proc_status_kb(const char *key)
{
	FILE *fp = NULL;
	char line[256] = {0};
	size_t key_len = strlen(key);
	long val = -1;

	fp = fopen("/proc/self/status", "r");
	if (!fp)
		return -1;
	while (fgets(line, sizeof(line), fp)) {
		char *colon = NULL;
		char *end = NULL;

		if (key_len >= sizeof(line) ||
		    strncmp(line, key, key_len) != 0 || line[key_len] != ':')
			continue;
		colon = line + key_len;
		val = strtol(colon + 1, &end, 10);
		if (end == colon + 1)
			val = -1;
		break;
	}
	fclose(fp);
	return val;
}

int set_fb_layer_alpha(int fb0_fd, int val)
{
	int ret = 0;
	struct aicfb_alpha_config alpha = {0};

	if (fb0_fd < 0)
		return -1;

	alpha.layer_id = 1;
	alpha.enable = 1;
	alpha.mode = 1;
	alpha.value = val;
	ret = ioctl(fb0_fd, AICFB_UPDATE_ALPHA_CONFIG, &alpha);
	if (ret < 0)
		loge("fb ioctl() AICFB_UPDATE_ALPHA_CONFIG failed!");

	return ret;
}

#define MIN(a, b) ((a) < (b) ? (a) : (b))
void video_layer_set(int fb0_fd, struct mpp_buf *picture_buf, struct frame_info* frame)
{
	struct aicfb_layer_data layer = {0};
	int dmabuf_num = 0;
	struct dma_buf_info dmabuf_fd[3] = {0};
	int i = 0;

	if (fb0_fd < 0)
		return;

	layer.layer_id = AICFB_LAYER_TYPE_VIDEO;
	layer.enable = 1;
	if (picture_buf->format == MPP_FMT_YUV420P || picture_buf->format == MPP_FMT_NV12
	  || picture_buf->format == MPP_FMT_NV21) {
		  // rgb format not support scale
		layer.scale_size.width = SCREEN_WIDTH;
		layer.scale_size.height= SCREEN_HEIGHT;
	}

	layer.pos.x = 0;
	layer.pos.y = 0;
	memcpy(&layer.buf, picture_buf, sizeof(struct mpp_buf));

	if (picture_buf->format == MPP_FMT_ARGB_8888) {
		dmabuf_num = 1;
	} else if (picture_buf->format == MPP_FMT_RGBA_8888) {
		dmabuf_num = 1;
	} else if (picture_buf->format == MPP_FMT_RGB_888) {
		dmabuf_num = 1;
	} else if (picture_buf->format == MPP_FMT_YUV420P) {
		dmabuf_num = 3;
	} else if (picture_buf->format == MPP_FMT_NV12 || picture_buf->format == MPP_FMT_NV21) {
		dmabuf_num = 2;
	} else if (picture_buf->format == MPP_FMT_YUV444P) {
		dmabuf_num = 3;
	} else if (picture_buf->format == MPP_FMT_YUV422P) {
		dmabuf_num = 3;
	} else if (picture_buf->format == MPP_FMT_YUV400) {
		dmabuf_num = 1;
	} else {
		loge("no support picture foramt %d, default argb8888", picture_buf->format);
	}

	//* add dmabuf to de driver
	if(!frame->used) {
		for(i=0; i<dmabuf_num; i++) {
			frame->fd[i] = picture_buf->fd[i];
			dmabuf_fd[i].fd = picture_buf->fd[i];
			if (ioctl(fb0_fd, AICFB_ADD_DMABUF, &dmabuf_fd[i]) < 0)
				loge("fb ioctl() AICFB_UPDATE_LAYER_CONFIG failed!");
		}
		frame->used = 1;
		frame->fd_num = dmabuf_num;
	} else {

	}

	logi("width: %d, height %d, stride: %d, %d, crop_en: %d, crop_w: %d, crop_h: %d",
		layer.buf.size.width, layer.buf.size.height,
		layer.buf.stride[0], layer.buf.stride[1], layer.buf.crop_en,
		layer.buf.crop.width, layer.buf.crop.height);
	//* display
	if (ioctl(fb0_fd, AICFB_UPDATE_LAYER_CONFIG, &layer) < 0)
		loge("fb ioctl() AICFB_UPDATE_LAYER_CONFIG failed!");

	//* wait vsync (wait layer config)
	ioctl(fb0_fd, AICFB_WAIT_FOR_VSYNC, NULL);
}

static int send_data(struct dec_ctx *data, unsigned char* buf, int buf_size)
{
	int ret = 0, retry = 0;
	struct mpp_packet packet = {0};
	memset(&packet, 0, sizeof(struct mpp_packet));

	// get an empty packet
	do {
		if(data->dec_err) {
			loge("decode error, break now");
			return -1;
		}

		ret = mpp_decoder_get_packet(data->decoder, &packet, buf_size);
		//logd("mpp_dec_get_packet ret: %x", ret);
		if (ret == 0) {
			break;
		}
		/* a packet the pool cannot hold would spin here forever */
		if (++retry > 3000) {
			loge("get packet timeout, size: %d", buf_size);
			return -1;
		}
		usleep(1000);
	} while (1);

	memcpy(packet.data, buf, buf_size);
	packet.size = buf_size;

	if (data->stream_eos)
		packet.flag |= PACKET_FLAG_EOS;

	ret = mpp_decoder_put_packet(data->decoder, &packet);
	logd("mpp_dec_put_packet ret %d", ret);

	return ret;
}

static void save_visible_plane(FILE *fp, unsigned char *plane, int stride,
			       int x, int y, int rows, int row_bytes)
{
	unsigned char *p = plane + (size_t)y * stride + x;
	int i = 0;

	if (row_bytes == stride) {	/* no horizontal padding: one write */
		fwrite(p, 1, (size_t)stride * rows, fp);
		return;
	}

	for (i = 0; i < rows; i++)
		fwrite(p + (size_t)i * stride, 1, row_bytes, fp);
}

#define CMP_MB_SIZE	16

/*
 * Compare one tightly packed reference plane against the mapped frame.  Stop
 * at the first differing pixel and report the frame and macroblock.
 */
static int cmp_plane(struct dec_ctx *data, int frame_idx, const char *name,
		     const unsigned char *ref, const unsigned char *dec,
		     int dec_stride, int w, int h, int shift, int interleaved,
		     int mb_cols)
{
	int x = 0, y = 0;

	for (y = 0; y < h; y++) {
		for (x = 0; x < w; x++) {
			int r = ref[(size_t)y * w + x];
			int d = r - dec[(size_t)y * dec_stride + x];
			int diff = d < 0 ? -d : d;
			int lx = 0, ly = 0;

			if (diff <= data->cmp_tol)
				continue;

			lx = interleaved ? (x & ~1) : (x << shift);
			ly = interleaved ? (y << 1) : (y << shift);
			printf("[compare] frame %d: %s mb %d (x=%d,y=%d) "
			       "pixel(%d,%d) ref=%d dec=%d diff=%d\n",
			       frame_idx, name,
			       (ly / CMP_MB_SIZE) * mb_cols + lx / CMP_MB_SIZE,
			       lx / CMP_MB_SIZE, ly / CMP_MB_SIZE, lx, ly,
			       r, dec[(size_t)y * dec_stride + x], diff);
			return 1;
		}
	}
	return 0;
}

/* Return the number of planes and the byte size of each one. */
static int get_plane_layout(struct mpp_buf *video, int data_size[3])
{
	int frame_size = video->size.height * video->stride[0];

	switch (video->format) {
	case MPP_FMT_YUV420P:
		data_size[0] = frame_size;
		data_size[1] = data_size[2] = frame_size / 4;
		return 3;
	case MPP_FMT_NV12:
	case MPP_FMT_NV21:
		data_size[0] = frame_size;
		data_size[1] = frame_size / 2;
		return 2;
	case MPP_FMT_YUV444P:
		data_size[0] = frame_size;
		data_size[1] = data_size[2] = frame_size;
		return 3;
	case MPP_FMT_YUV422P:
		data_size[0] = frame_size;
		data_size[1] = data_size[2] = frame_size / 2;
		return 3;
	default:
		data_size[0] = frame_size;
		return 1;
	}
}

/* Save one plane, cropping away the padding when requested. */
static void save_plane(FILE *fp, struct mpp_buf *video, int plane,
		       unsigned char *data, int size)
{
	int x = video->crop.x, y = video->crop.y;
	int w = video->crop.width, h = video->crop.height;

	if (video->format != MPP_FMT_YUV420P || !video->crop_en) {
		fwrite(data, 1, size, fp);
		return;
	}
	if (plane) {
		x /= 2;
		y /= 2;
		w /= 2;
		h /= 2;
	}
	save_visible_plane(fp, data, video->stride[plane], x, y, h, w);
}

static int map_planes(struct mpp_buf *video, FILE *fp_save,
		      unsigned char *hw_data[3], int data_size[3], int comp)
{
	int i = 0;

	for (i = 0; i < comp; i++) {
		hw_data[i] = mmap(NULL, data_size[i], PROT_READ, MAP_SHARED,
				  video->fd[i], 0);
		if (hw_data[i] == MAP_FAILED) {
			loge("dmabuf alloc mmap failed!");
			return -1;
		}
		if (fp_save)
			save_plane(fp_save, video, i, hw_data[i], data_size[i]);
	}
	return 0;
}

static void unmap_planes(unsigned char *hw_data[3], int data_size[3], int comp)
{
	int i = 0;

	for (i = 0; i < comp; i++) {
		if (hw_data[i] && hw_data[i] != MAP_FAILED)
			munmap(hw_data[i], data_size[i]);
	}
}

/* Size of a tightly packed reference frame. */
static size_t ref_frame_size(struct mpp_buf *video, int data_size[3])
{
	int w = video->size.width;
	int h = video->size.height;
	size_t ch = (h + 1) / 2;

	if (video->format == MPP_FMT_YUV420P)
		return (size_t)w * h + 2 * (size_t)((w + 1) / 2) * ch;
	if (video->format == MPP_FMT_NV12 || video->format == MPP_FMT_NV21)
		return (size_t)w * h + (size_t)w * ch;
	return (size_t)data_size[0] + data_size[1] + data_size[2];
}

/* Compare packed planes byte by byte. */
static int cmp_raw_planes(struct dec_ctx *data, int frame_idx,
			  const unsigned char *ref, unsigned char *hw_data[3],
			  int data_size[3], int comp)
{
	int off = 0, i = 0;

	for (i = 0; i < comp; i++) {
		int j = 0;

		for (j = 0; j < data_size[i]; j++) {
			int r = ref[off + j];
			int d = r - hw_data[i][j];
			int diff = d < 0 ? -d : d;

			if (diff <= data->cmp_tol)
				continue;
			printf("[compare] frame %d: plane %d byte %d "
			       "ref=%d dec=%d diff=%d\n", frame_idx, i,
			       j, r, hw_data[i][j], diff);
			return 1;
		}
		off += data_size[i];
	}
	return 0;
}

/* Compare all planes of one decoded frame against the reference. */
static int cmp_frame(struct dec_ctx *data, int frame_idx,
		     struct mpp_buf *video, const unsigned char *ref,
		     unsigned char *hw_data[3], int data_size[3], int comp)
{
	int w = video->size.width;
	int h = video->size.height;
	int cw = (w + 1) / 2;
	int ch = (h + 1) / 2;
	int mb_cols = (w + CMP_MB_SIZE - 1) / CMP_MB_SIZE;

	if (video->format == MPP_FMT_YUV420P) {
		if (cmp_plane(data, frame_idx, "Y", ref, hw_data[0],
			      video->stride[0], w, h, 0, 0, mb_cols))
			return 1;
		if (cmp_plane(data, frame_idx, "U", ref + (size_t)w * h,
			      hw_data[1], video->stride[1], cw, ch, 1, 0,
			      mb_cols))
			return 1;
		return cmp_plane(data, frame_idx, "V",
				 ref + (size_t)w * h + (size_t)cw * ch,
				 hw_data[2], video->stride[2], cw, ch, 1, 0,
				 mb_cols);
	}
	if (video->format == MPP_FMT_NV12 || video->format == MPP_FMT_NV21) {
		if (cmp_plane(data, frame_idx, "Y", ref, hw_data[0],
			      video->stride[0], w, h, 0, 0, mb_cols))
			return 1;
		return cmp_plane(data, frame_idx, "UV", ref + (size_t)w * h,
				 hw_data[1], video->stride[1], w, ch, 0, 1,
				 mb_cols);
	}
	return cmp_raw_planes(data, frame_idx, ref, hw_data, data_size,
			      comp);
}

/* Compare the mapped frame against the reference loaded from fp, in memory. */
static int cmp_data(struct dec_ctx *data, FILE *fp, struct mpp_buf *video,
		    FILE *fp_save, int frame_idx)
{
	int ret = 0, comp = 0, bad = 0;
	int data_size[3] = {0, 0, 0};
	unsigned char *hw_data[3] = {0};
	unsigned char *ref = NULL;
	size_t fsz = 0;

	comp = get_plane_layout(video, data_size);

	ret = map_planes(video, fp_save, hw_data, data_size, comp);
	if (ret)
		goto out;

	if (!fp || !data->cmp_en) {
		if (!fp_save) {
			logw("not compare data");
			ret = -1;
		}
		goto out;
	}
	if (data->cmp_stop)
		goto out;

	fsz = ref_frame_size(video, data_size);
	data->cmp_frame_size = fsz;

	ref = malloc(fsz);
	if (!ref || fread(ref, 1, fsz, fp) != fsz) {
		printf("[compare] frame %d: reference ended early\n", frame_idx);
		data->cmp_stop = 1;
		data->cmp_data_err = 1;
		goto out;
	}

	bad = cmp_frame(data, frame_idx, video, ref, hw_data, data_size,
			comp);

	data->cmp_frames++;
	if (bad) {
		data->cmp_bad_frames++;
		data->cmp_data_err = 1;
	}

out:
	unmap_planes(hw_data, data_size, comp);
	free(ref);

	return ret;
}

static void swap(int *a, int *b)
{
	int tmp = *a;
	*a = *b;
	*b = tmp;
}

void* render_thread(void *p)
{
	struct dec_ctx *data = (struct dec_ctx*)p;
#ifdef MIDDLEWARE
	struct aic_video_render *render = NULL;
#endif
	struct mpp_frame frame[2] = { 0 };
	int cur_frame_id = 0, last_frame_id = 1;
	int frame_num = 0, ret = 0;
	long long total_start = 0, window_start = 0, now = 0;
	int fps_cnt = 0, total_cnt = 0;

#ifdef MIDDLEWARE
	if (data->display_en) {
		aic_video_render_create(&render);
		if (render)
			aic_video_render_init(render, AICFB_LAYER_TYPE_VIDEO, 0);
	}
#endif

	total_start = window_start = get_now_us();
	while (!data->render_eos) {
		memset(&frame[cur_frame_id], 0, sizeof(struct mpp_frame));

		if (data->dec_err) {
			data->render_eos = 1;
			break;
		}

		ret = mpp_decoder_get_frame(data->decoder, &frame[cur_frame_id]);
		if (ret == DEC_NO_RENDER_FRAME || ret == DEC_ERR_FM_NOT_CREATE
		    || ret == DEC_NO_EMPTY_FRAME) {
			usleep(1000);
			continue;
		} else if (ret) {
			logw("mpp_dec_get_frame error, ret: %x", ret);
			data->dec_err = 1;
			break;
		}

		data->render_eos = frame[cur_frame_id].flags & FRAME_FLAG_EOS;
		logi("decode_get_frame successful: frame id %d, number %d, flag: %d",
			frame[cur_frame_id].id, frame_num, frame[cur_frame_id].flags);

		/* the pool is steady during decode; a periodic sample is enough */
		if ((frame_num % 10) == 0)
			sample_heap(data);

		if (frame[cur_frame_id].flags & FRAME_FLAG_ERROR)
			loge("frame error");

		// compare / save data
		if ((data->cmp_en || data->fp_save) &&
		    cmp_data(data, data->fp_yuv, &frame[cur_frame_id].buf,
			     data->fp_save, frame_num))
			data->cmp_data_err = 1;

#ifdef MIDDLEWARE
		if (render)
			aic_video_render_rend(render, &frame[cur_frame_id]);
#endif

		if (frame_num)
			mpp_decoder_put_frame(data->decoder, &frame[last_frame_id]);

		swap(&cur_frame_id, &last_frame_id);

		/* count frames in wall-clock windows, print every 1 second */
		fps_cnt++;
		total_cnt++;
		now = get_now_us();
		if (now - window_start >= FPS_INTERVAL_US) {
			double fps = 0, avg_fps = 0;

			fps = (double)fps_cnt * 1000000.0 / (double)(now - window_start);
			avg_fps = (double)total_cnt * 1000000.0
				  / (double)(now - total_start);
			printf("decode speed info: fps: %.2f, avg_fps: %.2f\n", fps, avg_fps);
			window_start = now;
			fps_cnt = 0;
		}
		frame_num++;
	}

	mpp_decoder_put_frame(data->decoder, &frame[last_frame_id]);
	sample_heap(data);

	/* keep the run totals for the -t summary */
	now = get_now_us();
	data->fps_frames = total_cnt;
	data->fps_time_us = (now > total_start) ? now - total_start : 0;

	/* print the remainder of the last partial window */
	if (fps_cnt > 0 && now > window_start) {
		double fps = 0, avg_fps = 0;

		fps = (double)fps_cnt * 1000000.0 / (double)(now - window_start);
		avg_fps = (double)total_cnt * 1000000.0 / (double)(now - total_start);
		printf("decode speed info: frames: %d, fps: %.2f, avg_fps: %.2f\n",
		       fps_cnt, fps, avg_fps);
	}

#ifdef MIDDLEWARE
	if (render) {
		aic_video_render_destroy(render);
		render = NULL;
	}
#endif

	return NULL;
}

void* decode_thread(void *p)
{
	struct dec_ctx *data = (struct dec_ctx*)p;
	int ret = 0;

	int dec_num = 0;
	//while(!dec_num) {
	while(!data->render_eos) {
		long long t0 = get_now_us();

		ret = mpp_decoder_decode(data->decoder);
		if (ret == 0) {
			data->decode_us += get_now_us() - t0;
			data->decode_frames++;
		}
		if (ret == DEC_NO_READY_PACKET || ret == DEC_NO_EMPTY_FRAME) {
			logi("decode ret: %d", ret);
			usleep(1000);
			continue;
		}
		if (ret < 0) {
			/* negative is fatal: stop instead of spinning forever */
			logw("decode ret: %x", ret);
			data->dec_err = 1;
			break;
		}
		if (ret > 0) {
			/* other "try later" code */
			usleep(1000);
			continue;
		}

		dec_num ++;
		usleep(1000);
	}

	return NULL;
}

static int detect_dec_type(const char *filename, struct dec_ctx *data,
			     char *yuv_file_name, size_t name_size)
{
	int dec_type = detect_type_by_ext(filename);
	logi("file type: 0x%02X", dec_type);

	if (dec_type != MPP_CODEC_VIDEO_DECODER_UNKOWN && data->cmp_en) {
		const char *base = strrchr(filename, '/');
		size_t dlen = strlen(data->yuv_dir);
		char *slash = NULL;
		char *dot = NULL;

		base = base ? base + 1 : filename;
		if (dlen)
			snprintf(yuv_file_name, name_size, "%s%s%s", data->yuv_dir,
				 data->yuv_dir[dlen - 1] == '/' ? "" : "/", base);
		else
			snprintf(yuv_file_name, name_size, "%s", filename);

		/* replace the extension of the basename only */
		slash = strrchr(yuv_file_name, '/');
		dot = strrchr(slash ? slash + 1 : yuv_file_name, '.');
		if (dot)
			snprintf(dot, name_size - (size_t)(dot - yuv_file_name),
				 ".yuv");
		logi("reference yuv: %s", yuv_file_name);
		data->fp_yuv = fopen(yuv_file_name, "rb");
		if (data->fp_yuv == NULL)
			loge("reference yuv open failed: %s (%d)",
			     yuv_file_name, errno);
	}
	return dec_type;
}

static int send_h264_data(struct dec_ctx *data, int file_fd)
{
	struct bit_stream_parser *parser = bs_create(file_fd);
	if (parser == NULL) {
		loge("bs_create failed");
		return -1;
	}

	struct mpp_packet packet = {0};
	memset(&packet, 0, sizeof(struct mpp_packet));

	while ((packet.flag & PACKET_FLAG_EOS) == 0) {
		int ret = 0, retry = 0;

		memset(&packet, 0, sizeof(struct mpp_packet));
		if (data->input_by_frame)
			ret = bs_prefetch_frame(parser, &packet);
		else
			ret = bs_prefetch(parser, &packet);
		if (ret < 0 || packet.size <= 0) {
			/* parser error or nothing to feed: stop instead of spinning */
			loge("bs_prefetch failed, ret: %d, size: %d", ret, (int)packet.size);
			bs_close(parser);
			return -1;
		}
		logi("bs_prefetch, size: %d", packet.size);

		do {
			if (data->dec_err) {
				loge("decode error, break now");
				bs_close(parser);
				return -1;
			}
			ret = mpp_decoder_get_packet(data->decoder, &packet, packet.size);
			if (ret == 0)
				break;
			/* a packet the pool cannot hold would spin here forever */
			if (++retry > 3000) {
				loge("get packet timeout, size: %d", (int)packet.size);
				bs_close(parser);
				return -1;
			}
			usleep(1000);
		} while (1);

		bs_read(parser, &packet);
		mpp_decoder_put_packet(data->decoder, &packet);
	}

	bs_close(parser);
	return 0;
}

static int send_raw_data(struct dec_ctx *data, int file_fd, size_t buf_size)
{
	unsigned char *buf = malloc(buf_size);
	if (!buf) {
		loge("malloc buf failed");
		return -1;
	}

	if (read(file_fd, buf, buf_size) <= 0) {
		loge("read data error");
		free(buf);
		return -1;
	}

	data->stream_eos = 1;
	send_data(data, buf, buf_size);
	free(buf);
	return 0;
}

/*
 * Send an MPEG1/2/4 elementary stream one frame per packet.
 */
static int send_mpeg_data(struct dec_ctx *data, int file_fd, size_t buf_size,
			  int dec_type)
{
	unsigned char *buf = NULL;
	size_t off[MAX_ES_FRAME] = {0};		/* one start position per frame */
	int num = 0, ret = 0;
	size_t i = 0;
	unsigned char frame_code = (dec_type == MPP_CODEC_VIDEO_DECODER_MPEG4) ?
				    0xb6 : 0x00;

	buf = malloc(buf_size);
	if (!buf) {
		loge("malloc buf failed");
		return -1;
	}

	if (read(file_fd, buf, buf_size) <= 0) {
		loge("read data error");
		free(buf);
		return -1;
	}

	if (frame_code == 0x00) {
		/* MPEG1/2: drop container noise, start at first video code */
		for (i = 0; i + 3 < buf_size; i++)
			if (buf[i] == 0 && buf[i + 1] == 0 && buf[i + 2] == 1 &&
			    (buf[i + 3] == 0x00 || buf[i + 3] == 0xb3 ||
			     buf[i + 3] == 0xb8))
				break;
		if (i + 3 >= buf_size)		/* no start code found */
			i = 0;
		off[num++] = i;
	} else {
		off[num++] = 0;			/* MPEG4: keep VOL headers */
	}

	/* collect a packet boundary at every frame start code */
	for (i = off[num - 1] + 4; i + 3 < buf_size; i++) {
		if (buf[i] == 0 && buf[i + 1] == 0 && buf[i + 2] == 1 &&
		    buf[i + 3] == frame_code) {
			if (num < MAX_ES_FRAME)
				off[num++] = i;
			else
				logw("more than %d frames, truncate", MAX_ES_FRAME);
			i += 3;
		}
	}

	for (i = 0; i < (size_t)num; i++) {
		struct mpp_packet packet = {0};
		size_t size = (i + 1 < (size_t)num) ? off[i + 1] - off[i]
						    : buf_size - off[i];

		memset(&packet, 0, sizeof(packet));
		int retry = 0;
		do {
			if (data->dec_err) {
				loge("decode error, break now");
				ret = -1;
				goto out;
			}
			ret = mpp_decoder_get_packet(data->decoder, &packet, size);
			if (ret == 0)
				break;
			/* a packet the pool cannot hold would spin here forever */
			if (++retry > 3000) {
				loge("get packet timeout, size: %zu", size);
				ret = -1;
				goto out;
			}
			usleep(1000);
		} while (1);

		memcpy(packet.data, buf + off[i], size);
		packet.size = size;
		if (i + 1 == (size_t)num)
			packet.flag |= PACKET_FLAG_EOS;	/* last frame */
		ret = mpp_decoder_put_packet(data->decoder, &packet);
		if (ret) {
			loge("put packet[%zu] failed, ret: %d", i, ret);
			ret = -1;
			goto out;
		}
	}

out:
	free(buf);
	return ret;
}

/*
 * Find the start of the next image (SOI: FF D8 FF) in buf[from, len).
 * Inside entropy coded data every 0xFF is stuffed as FF 00, so FFD8FF can
 * only be a real SOI.
 */
static size_t mjpeg_find_soi(const unsigned char *buf, size_t from, size_t len)
{
	size_t i = 0;

	for (i = from; i + 2 < len; i++) {
		if (buf[i] == 0xff && buf[i + 1] == 0xd8 && buf[i + 2] == 0xff)
			return i;
	}
	return len;
}

/* .mjpeg is a stream of concatenated JPEG images, .jpg/.jpeg is a single one */
static int is_mjpeg_stream(const char *filename)
{
	const char *ext = strrchr(filename, '.');

	return ext && !strncmp(ext, ".mjpeg", 6);
}

/*
 * Send an MJPEG elementary stream one JPEG image per packet.
 */
static int send_mjpeg_data(struct dec_ctx *data, int file_fd, size_t buf_size)
{
	unsigned char *buf = NULL, *nb = NULL;
	size_t cap = 0, len = 0, start = 0, next = 0, size = 0;
	int eof = 0, first = 1, ret = 0, frames = 0;
	ssize_t n = 0;

	logi("mjpeg es size: %zu", buf_size);

	/* allocate up front so that buf is never NULL while len > 0 */
	cap = MJPEG_READ_CHUNK * 4;
	buf = malloc(cap);
	if (!buf) {
		loge("malloc buf failed");
		return -1;
	}

	while (1) {
		if (first) {
			/* the first packet must start at SOI, the decoder
			 * checks the first two bytes of every packet */
			start = mjpeg_find_soi(buf, 0, len);
			if (start >= len) {
				if (!eof) {
					start = 0;
					goto need_data;
				}
				loge("no SOI found, not a mjpeg stream?");
				ret = -1;
				goto out;
			}
			first = 0;
		}

		next = mjpeg_find_soi(buf, start + 3, len);
		if (next >= len && !eof) {
			if (len - start >= MJPEG_FRAME_MAX) {
				loge("jpeg frame bigger than %d, stop", MJPEG_FRAME_MAX);
				ret = -1;
				goto out;
			}
			goto need_data;
		}

		size = next - start;
		/* also covers the eof case, where the check above is skipped */
		if (size == 0 || size >= MJPEG_FRAME_MAX) {
			loge("invalid jpeg frame size %zu, stop", size);
			ret = -1;
			goto out;
		}

		data->stream_eos = (next >= len);	/* last image */
		ret = send_data(data, buf + start, size);
		if (ret) {
			loge("put packet[%d] failed, ret: %d", frames, ret);
			ret = -1;
			goto out;
		}
		frames++;

		if (next >= len)		/* last image sent */
			break;

		/* slide the window: keep only what follows the current image */
		memmove(buf, buf + next, len - next);
		len -= next;
		start = 0;
		continue;

need_data:
		if (!eof) {
			if (len + MJPEG_READ_CHUNK > cap) {
				cap *= 2;
				nb = realloc(buf, cap);
				if (!nb) {
					loge("realloc buf failed");
					ret = -1;
					goto out;
				}
				buf = nb;
			}
			n = read(file_fd, buf + len, cap - len);
			if (n > 0) {
				len += n;
			} else if (n == 0) {
				eof = 1;
			} else {
				loge("read data error");
				ret = -1;
				goto out;
			}
		}
	}

	ret = 0;

out:
	logi("mjpeg es frames: %d", frames);
	free(buf);
	return ret;
}

static int setup_decoder(struct dec_ctx *data, int dec_type,
			 const char *filename, size_t buf_size)
{
	struct decode_config config = {0};
	int ret = 0;

	data->decoder = mpp_decoder_create(dec_type);
	if (!data->decoder) {
		loge("mpp_dec_create failed");
		return -1;
	}

	if (dec_type == MPP_CODEC_VIDEO_DECODER_PNG) {
		config.bitstream_buffer_size = (buf_size + 1023) & (~1023);
	} else if (dec_type == MPP_CODEC_VIDEO_DECODER_MJPEG) {
		config.bitstream_buffer_size = is_mjpeg_stream(filename) ?
					       MJPEG_FRAME_MAX :
					       (buf_size + 1023) & (~1023);
	} else if (dec_type == MPP_CODEC_VIDEO_DECODER_H264) {
		config.bitstream_buffer_size = 2 * H264_BS_BUF_SIZE;
	} else {
		config.bitstream_buffer_size = H264_BS_BUF_SIZE;
	}
	config.extra_frame_num = 1;
	config.packet_count = 10;
	config.pix_fmt = data->output_format;
	if (dec_type == MPP_CODEC_VIDEO_DECODER_PNG)
		config.pix_fmt = MPP_FMT_ARGB_8888;

	ret = mpp_decoder_init(data->decoder, &config);
	if (ret) {
		logd("%p mpp_dec_init type %d failed", data->decoder, dec_type);
		return ret;
	}

	if (data->drop_b_frame && dec_type == MPP_CODEC_VIDEO_DECODER_H264) {
		int enable = 1;

		mpp_decoder_control(data->decoder, MPP_DEC_SET_DROP_B_FRAME,
				    &enable);
		logi("enable B-frame drop");
	}
	if (data->rot_flip_flag) {
		logw("rot_flip_flag: %d", data->rot_flip_flag);
		mpp_decoder_control(data->decoder,
				    MPP_DEC_INIT_CMD_SET_ROT_FLIP_FLAG,
				    &data->rot_flip_flag);
	}
	return 0;
}

static int feed_stream(struct dec_ctx *data, int file_fd, size_t buf_size,
		       int dec_type, const char *filename)
{
	if (dec_type == MPP_CODEC_VIDEO_DECODER_H264)
		return send_h264_data(data, file_fd);
	if (dec_type == MPP_CODEC_VIDEO_DECODER_MPEG12 ||
	    dec_type == MPP_CODEC_VIDEO_DECODER_MPEG4)
		return send_mpeg_data(data, file_fd, buf_size, dec_type);
	if (dec_type == MPP_CODEC_VIDEO_DECODER_MJPEG &&
	    is_mjpeg_stream(filename))
		return send_mjpeg_data(data, file_fd, buf_size);
	return send_raw_data(data, file_fd, buf_size);
}

static void print_compare_summary(struct dec_ctx *data)
{
	if (!data->cmp_en)
		return;

	if (!data->fp_yuv) {
		printf("[compare] no reference yuv\n");
		data->cmp_data_err = 1;
		return;
	}
	printf("[compare] summary: %d frame(s), %d bad\n",
	       data->cmp_frames, data->cmp_bad_frames);
	if (data->cmp_frames == 0)
		data->cmp_data_err = 1;
}

/* Warn when the reference still has data after the last decoded frame. */
static void check_reference_leftover(struct dec_ctx *data)
{
	struct stat st = {0};
	long pos = 0;
	size_t remain = 0;

	if (!data->cmp_en || !data->fp_yuv || data->cmp_frame_size == 0)
		return;

	pos = ftell(data->fp_yuv);
	if (pos < 0 || fstat(fileno(data->fp_yuv), &st) != 0 ||
	    st.st_size <= pos)
		return;

	remain = (size_t)st.st_size - (size_t)pos;
	printf("[compare] reference has %zu extra byte(s) (%zu frame(s) of "
	       "%zu byte(s)), check frame rate/alignment\n",
	       remain, remain / data->cmp_frame_size, data->cmp_frame_size);
}

static void write_result(struct dec_ctx *data, const char *filename, int ret)
{
	if (!data->fp_result)
		return;

	if (data->fp_yuv == NULL)
		fprintf(data->fp_result, "%s: not compare data\n", filename);
	else if (ret < 0)
		fprintf(data->fp_result, "%s: fail (compared=%d bad=%d)\n",
			filename, data->cmp_frames, data->cmp_bad_frames);
	else
		fprintf(data->fp_result, "%s: pass (compared=%d)\n",
			filename, data->cmp_frames);
	fflush(data->fp_result);
}

static void cleanup_decoder(struct dec_ctx *data, int file_fd)
{
	if (data->decoder) {
		mpp_decoder_destory(data->decoder);
		data->decoder = NULL;
	}
	if (data->fp_yuv) {
		fclose(data->fp_yuv);
		data->fp_yuv = NULL;
	}
	if (file_fd >= 0)
		close(file_fd);
}

int dec_decode(struct dec_ctx *data, char *filename)
{
	int ret = 0, file_fd = -1, dec_type = 0;
	size_t buf_size = 0;
	pthread_t render_thread_id = 0, decode_thread_id = 0;
	char yuv_file_name[1024] = {0};

	logd("dec_test start");

	data->decode_us = 0;
	data->decode_frames = 0;
	data->heap_base_kb = mpp_heap_used_kb();
	data->heap_peak_kb = data->heap_base_kb;
	data->heap_end_kb = -1;
	data->rss_base_kb = proc_status_kb("VmRSS");
	data->rss_end_kb = -1;
	data->rss_hwm_kb = -1;

	dec_type = detect_dec_type(filename, data, yuv_file_name, sizeof(yuv_file_name));

	file_fd = open(filename, O_RDONLY);
	if (file_fd < 0) {
		loge("failed to open input file %s", filename);
		ret = -1;
		goto out;
	}
	buf_size = lseek(file_fd, 0, SEEK_END);
	lseek(file_fd, 0, SEEK_SET);

	ret = setup_decoder(data, dec_type, filename, buf_size);
	if (ret)
		goto out;

	/* capture decoder-instance and bitstream-buffer allocations */
	sample_heap(data);

	pthread_create(&decode_thread_id, NULL, decode_thread, data);
	pthread_create(&render_thread_id, NULL, render_thread, data);

	ret = feed_stream(data, file_fd, buf_size, dec_type, filename);

	if (ret < 0) {
		data->render_eos = 1;
		data->stream_eos = 1;
	}

	pthread_join(decode_thread_id, NULL);
	pthread_join(render_thread_id, NULL);

	print_compare_summary(data);
	check_reference_leftover(data);

	/* A feed failure is negative and must stay a failure.  Only the positive
	 * "nothing more to feed" sentinel on a clean EOS becomes success. */
	if (data->dec_err || data->cmp_data_err)
		ret = -1;
	else if (ret > 0 && data->stream_eos)
		ret = 0;

out:
	write_result(data, filename, ret);
	cleanup_decoder(data, file_fd);
	/* leak check: the heap should be back to heap_base_kb here */
	data->heap_end_kb = mpp_heap_used_kb();
	data->rss_end_kb = proc_status_kb("VmRSS");
	data->rss_hwm_kb = proc_status_kb("VmHWM");

	return ret;
}

static int read_dir(char* path, struct dec_ctx* dec_data)
{
	char* ptr = NULL;
	struct dirent* dir_file = NULL;
	DIR* dir = opendir(path);
	if(dir == NULL) {
		loge("read dir failed");
		return -1;
	}

	while((dir_file = readdir(dir))) {
		if(strncmp(dir_file->d_name, ".", 1) == 0 || strncmp(dir_file->d_name, "..", 2) == 0)
			continue;

		ptr = strrchr(dir_file->d_name, '.');
		if(ptr == NULL)
			continue;

		if (detect_type_by_ext(dir_file->d_name) == MPP_CODEC_VIDEO_DECODER_UNKOWN)
			continue;

		logi("name: %s", dir_file->d_name);
		snprintf(dec_data->file_input[dec_data->file_num], 1024, "%s%s", path, dir_file->d_name);
		logi("i: %d, filename: %s", dec_data->file_num, dec_data->file_input[dec_data->file_num]);
		dec_data->file_num ++;

		if(dec_data->file_num >= MAX_TEST_FILE)
			break;
	}

	closedir(dir);
	return 0;
}

static int parse_args(int argc, char *argv[], struct dec_ctx *dec_data)
{
	int opt = 0;
	while (1) {
		opt = getopt(argc, argv, "i:t:f:r:p:l:m:y:bdhscge:");
		if (opt == -1) {
			break;
		}
		switch (opt) {
		case 'i':
			strncpy(dec_data->file_input[0], optarg, 1023);
			dec_data->file_input[0][1023] = '\0';
			dec_data->file_num = 1;
			logd("file path: %s", dec_data->file_input[0]);

			break;
		case 'f':
			if (!strncmp(optarg, "nv12", 4)) {
				logi("output format nv12");
				dec_data->output_format = MPP_FMT_NV12;
			} else if(!strncmp(optarg, "nv21", 4)) {
				logi("output format nv21");
				dec_data->output_format = MPP_FMT_NV21;
			} else if(!strncmp(optarg, "yuv420", 6)) {
				logi("output format yuv420");
				dec_data->output_format = MPP_FMT_YUV420P;
			}
			break;
		case 'r':
			dec_data->rot_flip_flag |= parse_rotation(optarg);
			break;
		case 'p':
			if (optarg[0] == 'h')
				dec_data->rot_flip_flag |= MPP_FLIP_H;
			else if (optarg[0] == 'v')
				dec_data->rot_flip_flag |= MPP_FLIP_V;
			break;
		case 'l':
			dec_data->loop_num = atoi(optarg);
			break;
		case 'm':
			dec_data->input_by_frame = atoi(optarg);
			logi("input mode: %s", dec_data->input_by_frame ? "frame" : "slice");
			break;
		case 't':
			dec_data->dir_test = 1;
			read_dir(optarg, dec_data);
			break;
		case 'y':
			strncpy(dec_data->yuv_dir, optarg,
				sizeof(dec_data->yuv_dir) - 1);
			dec_data->yuv_dir[sizeof(dec_data->yuv_dir) - 1] = '\0';
			logi("reference yuv dir: %s", dec_data->yuv_dir);
			break;
		case 'd':
			dec_data->display_en = 1;
			break;
		case 'c':
			dec_data->cmp_en = 1;
			break;
		case 'e':
			dec_data->cmp_tol = atoi(optarg);
			if (dec_data->cmp_tol < 0)
				dec_data->cmp_tol = 0;
			logi("compare tolerance: %d", dec_data->cmp_tol);
			break;
		case 'b':
			dec_data->drop_b_frame = 1;
			logi("enable drop non-reference B-frames");
			break;
		case 'g':
			dec_data->query_rgb = 1;
			break;
		case 's':
			dec_data->save_data = 1;
			break;
		case 'h':
			print_help(argv[0]);
			return 1;
		default:
			return -1;
		}
	}
	return 0;
}

int main(int argc, char **argv)
{
	int ret = 0;
	int i = 0, j = 0;
	int total_runs = 0, total_pass = 0, total_fail = 0;
	int test_stats = getenv("MPP_TEST_STATS") != NULL;
	long long total_cmp = 0, total_bad = 0;
	long long start_us = 0, elapsed_us = 0;
	/* per-file totals for the -t summary */
	static long long file_frames[MAX_TEST_FILE];
	static long long file_time_us[MAX_TEST_FILE];
	static long long file_dec_us[MAX_TEST_FILE];
	static long long file_dec_frames[MAX_TEST_FILE];
	static int file_fail[MAX_TEST_FILE];

	static struct dec_ctx dec_data = {0};
	memset(&dec_data, 0, sizeof(struct dec_ctx));
	dec_data.output_format = MPP_FMT_YUV420P;
	dec_data.cmp_tol = 1;
	dec_data.display_en = 1;
	dec_data.rot_flip_flag = MPP_ROTATION_0;
	dec_data.loop_num = 1;

	ret = parse_args(argc, argv, &dec_data);
	if (ret > 0) {
		/* help already printed */
		ret = 0;
		goto out;
	}
	if (ret < 0) {
		print_help(argv[0]);
		ret = -1;
		goto out;
	}

	if(dec_data.file_num == 0) {
		print_help(argv[0]);
		ret = -1;
		goto out;
	}

	if (dec_data.query_rgb) {
		ret = query_rgb_support(dec_data.file_input[0]);
		goto out;
	}

	dec_data.fp_result = fopen("result.txt", "wb");
	if(dec_data.fp_result == NULL) {
		logw("file result open failed");
	}

	if(dec_data.save_data) {
		const char *yuv_dump = getenv("MPP_YUV_DUMP");

		dec_data.fp_save = fopen(yuv_dump ? yuv_dump : "save.bin", "wb");
		if(dec_data.fp_save == NULL)
			loge("dec_data.fp_save open failed, erron(%d)", errno);
	}

	start_us = get_now_us();

	for(j=0; j<dec_data.loop_num; j++) {
		logi("loop: %d", j);
		for(i=0; i<dec_data.file_num; i++) {
			dec_data.render_eos = 0;
			dec_data.stream_eos = 0;
			dec_data.cmp_data_err = 0;
			dec_data.dec_err = 0;
			dec_data.cmp_frames = 0;
			dec_data.cmp_bad_frames = 0;
			dec_data.cmp_stop = 0;
			dec_data.fps_frames = 0;
			dec_data.fps_time_us = 0;

			const char *base = NULL;

			memset(dec_data.frame_info, 0, sizeof(struct frame_info)*FRAME_BUF_NUM);
			ret = dec_decode(&dec_data, dec_data.file_input[i]);

			/* machine-readable per-run stats for the perf report */
			if (test_stats) {
				base = strrchr(dec_data.file_input[i], '/');
				base = base ? base + 1 : dec_data.file_input[i];
				printf("STAT|%s|%ld|%ld|%ld|%ld|%ld|%ld\n", base,
				       dec_data.heap_base_kb, dec_data.heap_peak_kb,
				       dec_data.heap_end_kb, dec_data.rss_base_kb,
				       dec_data.rss_end_kb, dec_data.rss_hwm_kb);
			}

			if (dec_data.fps_time_us > 0) {
				file_frames[i] += dec_data.fps_frames;
				file_time_us[i] += dec_data.fps_time_us;
			}
			file_dec_us[i] += dec_data.decode_us;
			file_dec_frames[i] += dec_data.decode_frames;
			total_runs++;
			if (0 == ret) {
				total_pass++;
				logi("test successful!");
			} else {
				total_fail++;
				file_fail[i] = 1;
				logw("test failed! ret %d", ret);
			}
			total_cmp += dec_data.cmp_frames;
			total_bad += dec_data.cmp_bad_frames;
		}
	}

	if (dec_data.dir_test) {
		elapsed_us = get_now_us() - start_us;
		ret = (total_runs && !total_fail) ? 0 : -1;

		printf("\n========== test summary ==========\n");
		printf("files: %d, runs: %d, pass: %d, fail: %d\n",
		       dec_data.file_num, total_runs, total_pass, total_fail);
		if (dec_data.cmp_en)
			printf("compared frames: %lld, bad frames: %lld\n",
			       total_cmp, total_bad);
		printf("elapsed: %.2f s\n", (double)elapsed_us / 1000000.0);
		printf("\nper-file average decode speed:\n");
		printf("  %-44s %7s frames  %6s fps  %6s s  %8s ms  %s\n",
		       "file", "frames", "fps", "time", "dec", "result");
		for (i = 0; i < dec_data.file_num; i++) {
			const char *name = strrchr(dec_data.file_input[i], '/');
			double avg_fps = file_time_us[i]
				? (double)file_frames[i] * 1000000.0
					  / (double)file_time_us[i]
				: 0.0;
			double dec_ms = file_dec_frames[i]
				? (double)file_dec_us[i] / file_dec_frames[i] / 1000.0
				: 0.0;

			name = name ? name + 1 : dec_data.file_input[i];
			printf("  %-44s %7lld frames  %6.2f fps  %6.2f s  %8.2f ms  %s\n",
			       name, file_frames[i], avg_fps,
			       (double)file_time_us[i] / 1000000.0,
			       dec_ms, file_fail[i] ? "FAIL" : "PASS");
		}
		printf("result: %s\n", ret == 0 ? "PASS" : "FAIL");
		printf("==================================\n");
	}

out:
	if(dec_data.fp_save)
		fclose(dec_data.fp_save);
	if(dec_data.fp_result)
		fclose(dec_data.fp_result);

	return ret;
}
