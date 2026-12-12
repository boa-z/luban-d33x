/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <che.jiang@artinchip.com>
 *  Desc:  recorder demo
 */

#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <getopt.h>
#include <stdbool.h>
#include <errno.h>
#include <sys/msg.h>
#include <linux/fb.h>
#include <video/artinchip_fb.h>
#include <sys/ioctl.h>

#define LOG_DEBUG
#include "aic_recorder.h"
#include "aic_storage.h"
#include "aic_video_in.h"
#include "aic_render.h"
#include "mpp_list.h"
#include "mpp_log.h"
#include "mpp_time.h"
#include "mpp_thread.h"
#include "mpp_mem.h"

#define RECORDER_RECORD_TIME  0x7FFFFFFF
#define RECORDER_OUTPUT_PATH  "/mnt/sdcard/"
//#define RECORDER_OUTPUT_PATH  "/mnt/udisk/"
#define FB_DEV                "/dev/fb0"

#define CMD_BUFFER_LEN        32
#define RECORDER_MSG_KEY      0x5245434D  /* "RECM" */
#define CAM_BUF_NUM           AIC_VIN_BUF_NUM_MAX
#define CAM_DEV_NUM_MAX       AIC_VIN_DEV_NUM_MAX

struct recorder_msg {
	long mtype;
	char mtext[CMD_BUFFER_LEN];
};

struct recorder_render_data {
	struct aic_video_render *render;
	bool render_init;
	int delay_commit;
};

struct recorder_cam_data {
	struct aic_vin *vin;
	int dev_id;
	int w, h;
	int pix_fmt;
	int framerate;
	int frame_size;
};

/* Tracks the buffers handed to the render, in the order they went in */
struct recorder_render_buf {
	struct mpp_list list;
	int index;
	bool in_list;
};

struct recorder_record_data {
	struct aic_recorder_frame frame[CAM_BUF_NUM];
	struct recorder_render_buf rbuf[CAM_BUF_NUM];
	struct mpp_list render_list;
	int render_cnt;
	int render_idx;
	int last_idx;
};

struct recorder_context {
	struct recorder_cam_data cam[CAM_DEV_NUM_MAX];
	struct recorder_render_data rd[CAM_DEV_NUM_MAX];
	struct recorder_record_data record[CAM_DEV_NUM_MAX];
	struct aicfb_alpha_config ui_alpha;
	struct aic_recorder_config config;
	struct aic_recorder *recorder;
	enum aic_vin_type vin_type;
	int fd_dev;
	int cam_num;
	int layer_num;

	int  width, height, fps, bitrate;
	char output_path[256];
	unsigned int record_time;
	bool audio_enable;
	bool render_flag;
	bool record_flag;
	bool recorder_stop;
	pthread_mutex_t lock;
	mpp_thread_t thread_rec;
	int msqid;
};

static struct recorder_context *g_recorder_ctx = NULL;

static void print_help(const char *prog)
{
	printf("name: %s\n", prog);
	printf("Usage: recoder_demo [options]:\n"
	       "\t-i                             vin source: dvp、csi\n"
	       "\t-t                             recoder time(s)\n"
	       "\t-o                             set output path\n"
	       "\t-w                             set video width\n"
	       "\t-g                             set video height\n"
	       "\t-f                             set video framerate\n"
	       "\t-b                             set video encoder bitrate\n"
	       "\t-d                             display to screen\n"
	       "\t-n                             camera number\n"
	       "\t-q                             set pic quality\n"
	       "\t-r                             record data\n"
	       "\t-a                             audio enable\n"
	       "\t-h                             help\n\n"
	       "Example1: recoder_demo -d -n 2 -t 60 -o /mnt/sdcard/\n");
}

static s32 event_handle(void *app_data, s32 event, s32 data1, s32 data2)
{
	struct recorder_context *ctx = (struct recorder_context *)app_data;

	switch (event) {
	case AIC_RECORDER_EVENT_COMPLETE:
		ctx->recorder_stop = true;
		break;
	case AIC_RECORDER_EVENT_NO_SPACE:
		break;
	default:
		break;
	}
	return 0;
}

static s32 giveback_buf(void *app_data, s32 event, void *buffer)
{
	struct aic_recorder_frame *rf;
	struct recorder_context *ctx;
	struct aic_vin_buf vb;
	int ret = 0;

	if (!app_data || !buffer || !g_recorder_ctx)
		return -1;

	ctx = g_recorder_ctx;
	switch (event) {
	case AIC_RECORDER_EVENT_RELEASE_VIDEO_FRAME:
		rf = (struct aic_recorder_frame *)buffer;
		memset(&vb, 0, sizeof(vb));
		vb.index = rf->mpp_frame.id;
		ret = aic_vin_put_frame(ctx->cam[rf->dev_id].vin, &vb);
		break;

	default:
		break;
	}

	return ret;
}

static int parse_options(struct recorder_context *ctx, int cnt, char **options)
{
	int argc = cnt;
	char **argv = options;
	int opt, value;

	if (!ctx || argc == 0 || !argv) {
		loge("recorder para error.");
		return -1;
	}
	optind = 0;
	while (1) {
		opt = getopt(argc, argv, "i:o:r:t:q:n:w:g:f:b:dah");
		if (opt == -1)
			break;
		switch (opt) {
		case 'i':
			if (0 == strncmp(optarg, "CSI", 3) ||
				0 == strncmp(optarg, "csi", 3)) {
				ctx->vin_type = AIC_VIN_CSI;
			}
			break;
		case 'o':
			snprintf(ctx->output_path, sizeof(ctx->output_path), "%s", optarg);
			break;
		case 'w':
			value = atoi(optarg);
			if (value > 0) {
				ctx->config.video_config.in_width = value;
				ctx->config.video_config.out_width = value;
			}
			break;
		case 'g':
			value = atoi(optarg);
			if (value > 0) {
				ctx->config.video_config.in_height = value;
				ctx->config.video_config.out_height = value;
			}
			break;
		case 'f':
			value = atoi(optarg);
			if (value > 0)
				ctx->config.video_config.out_frame_rate = value;
			break;
		case 'b':
			value = atoi(optarg);
			if (value > 0)
				ctx->config.video_config.out_bit_rate = value;
			break;
		case 't':
			ctx->record_time = atoi(optarg);
			break;
		case 'r':
			ctx->record_flag = atoi(optarg);
			break;
		case 'q':
			ctx->config.qfactor = atoi(optarg);
			break;
		case 'n':
			ctx->cam_num = atoi(optarg);
			if (ctx->cam_num < 1 || ctx->cam_num > CAM_DEV_NUM_MAX)
				ctx->cam_num = 1;
			break;
		case 'd':
			ctx->render_flag = true;
			break;
		case 'a':
			ctx->audio_enable = true;
			break;
		case 'h':
		default:
			print_help(argv[0]);
			return -1;
		}
	}
	return 0;
}


static int recorder_cam_init(struct recorder_context *ctx)
{
	struct recorder_cam_data *cam;
	struct aic_vin_attr attr;
	int i;

	if (ctx->vin_type == AIC_VIN_CSI)
		ctx->config.video_config.in_pix_fomat = MPP_FMT_NV16;

	for (i = 0; i < ctx->cam_num; i++) {
		cam = &ctx->cam[i];
		memset(cam, 0, sizeof(*cam));
		mpp_list_init(&ctx->record[i].render_list);
		cam->dev_id = i;
		cam->pix_fmt = ctx->config.video_config.in_pix_fomat;
		cam->framerate = ctx->config.video_config.out_frame_rate;
		if (aic_vin_create(&cam->vin) < 0) {
			loge("aic_vin_create failed for dev %d", i);
			return -1;
		}

		if (aic_vin_init(cam->vin, i, ctx->vin_type) < 0) {
			loge("aic_vin_init failed for dev %d", i);
			goto fail;
		}

		memset(&attr, 0, sizeof(attr));
		attr.width = ctx->config.video_config.in_width;
		attr.height = ctx->config.video_config.in_height;
		attr.pix_fmt = ctx->config.video_config.in_pix_fomat;
		attr.framerate = ctx->config.video_config.out_frame_rate;
		attr.buf_num = (ctx->vin_type == AIC_VIN_CSI) ? 
			AIC_VIN_BUF_NUM_MIN : CAM_BUF_NUM;

		if (aic_vin_set_attr(cam->vin, &attr) < 0) {
			loge("aic_vin_set_attr failed for dev %d", i);
			goto fail;
		}

		aic_vin_get_attr(cam->vin, &attr);
		cam->w = attr.width;
		cam->h = attr.height;
		cam->pix_fmt = attr.pix_fmt;

		if (cam->pix_fmt == MPP_FMT_NV16)
			cam->frame_size = cam->w * cam->h * 2;
		else
			cam->frame_size = (cam->w * cam->h * 3) >> 1;
	}

	return 0;

fail:
	for (i = 0; i < ctx->cam_num; i++) {
		cam = &ctx->cam[i];
		if (cam->vin) {
			aic_vin_destroy(cam->vin);
			cam->vin = NULL;
		}
	}
	return -1;
}

static void recorder_cam_deinit(struct recorder_context *ctx)
{
	for (int i = 0; i < ctx->cam_num; i++) {
		if (ctx->cam[i].vin) {
			aic_vin_destroy(ctx->cam[i].vin);
			ctx->cam[i].vin = NULL;
		}
	}
}

/* Scale the camera image into the tile by the same ratio, then center it.*/
static void calc_fit_rect(struct mpp_rect *tile, int img_w, int img_h,
			  struct mpp_rect *rect)
{
	if (img_w <= 0 || img_h <= 0 || tile->width <= 0 || tile->height <= 0) {
		*rect = *tile;
		return;
	}

	/* Compare img_w/img_h with tile->width/tile->height without FP */
	if ((long long)img_w * tile->height >
	    (long long)img_h * tile->width) {
		/* The image is wider than the tile, fit the width */
		rect->width = tile->width;
		rect->height = (long long)img_h * tile->width / img_w;
	} else {
		/* The image is taller, fit the height */
		rect->height = tile->height;
		rect->width = (long long)img_w * tile->height / img_h;
	}

	/* YUV formats prefer an even size */
	rect->width &= ~1;
	rect->height &= ~1;
	if (rect->width <= 0 || rect->height <= 0) {
		*rect = *tile;
		return;
	}

	rect->x = tile->x + (tile->width - rect->width) / 2;
	rect->y = tile->y + (tile->height - rect->height) / 2;
}

static int recorder_render_init(struct recorder_context *ctx)
{
	struct aicfb_alpha_config alpha = { 0 };
	struct mpp_size screen;
	struct mpp_rect tile;
	struct mpp_rect rect;
	int rows, cols;
	int i;

	ctx->fd_dev = open(FB_DEV, O_RDWR);
	if (ctx->fd_dev < 0) {
		loge("open /dev/fb0 fail");
		return -1;
	}

	ctx->layer_num = 1;
	ctx->ui_alpha.layer_id = AICFB_LAYER_TYPE_UI;
	ioctl(ctx->fd_dev, AICFB_GET_ALPHA_CONFIG, &ctx->ui_alpha);
	alpha.layer_id = AICFB_LAYER_TYPE_UI;
	alpha.enable = 1;
	alpha.mode = 1;
	alpha.value = 0;
	ioctl(ctx->fd_dev, AICFB_UPDATE_ALPHA_CONFIG, &alpha);

	if (aic_video_render_create(&ctx->rd[0].render) < 0) {
		loge("aic_video_render_create failed");
		goto fail;
	}
	if (aic_video_render_init(ctx->rd[0].render, 0, 0) < 0) {
		loge("aic_video_render_init failed");
		goto fail;
	}
	if (aic_video_render_get_screen_size(ctx->rd[0].render, &screen) < 0) {
		loge("aic_video_render_init failed");
		goto fail;
	}

	logi("Screen: %dx%d, cams: %d\n", screen.width, screen.height, ctx->cam_num);

	/* tile layout: 1=full, 2=2x1, 3-4=2x2 */
	cols = (ctx->cam_num <= 2) ? ctx->cam_num : 2;
	rows = (ctx->cam_num <= 2) ? 1 : 2;

	for (i = 0; i < ctx->cam_num; i++) {
		if (i > 0) {
			if (aic_video_render_create(&ctx->rd[i].render) < 0) {
				loge("render create failed for cam %d", i);
				goto fail;
			}
			if (aic_video_render_init(ctx->rd[i].render, i, 0) < 0) {
				loge("render init failed for cam %d", i);
				goto fail;
			}
			ctx->rd[i].render_init = true;
		}
		tile.x = (i % cols) * (screen.width / cols);
		tile.y = (i / cols) * (screen.height / rows);
		tile.width  = screen.width / cols;
		tile.height = screen.height / rows;

		calc_fit_rect(&tile, ctx->cam[i].w, ctx->cam[i].h, &rect);
		aic_video_render_set_dis_rect(ctx->rd[i].render, &rect);
		logi("Cam%d rect: [%d,%d] %dx%d, tile: [%d,%d] %dx%d, src: %dx%d",
		     i, rect.x, rect.y, rect.width, rect.height,
		     tile.x, tile.y, tile.width, tile.height,
		     ctx->cam[i].w, ctx->cam[i].h);

		/* set mult camera data diplay on single or mult layer*/
		ctx->rd[i].delay_commit = (i < ctx->cam_num - 1) ? 1 : 0;
		aic_video_render_control(ctx->rd[i].render, AIC_RENDER_CMD_DELAY_COMMIT,
						&ctx->rd[i].delay_commit);
	}

	return 0;
fail:
	for (int i = 0; i < ctx->cam_num; i++) {
		if (ctx->rd[i].render) {
			aic_video_render_destroy(ctx->rd[i].render);
			ctx->rd[i].render = NULL;
		}
	}
	if (ctx->fd_dev) {
		close(ctx->fd_dev);
		ctx->fd_dev = -1;
	}
	return -1;
}

static void recorder_render_deinit(struct recorder_context *ctx)
{
	if (ctx->fd_dev > 0) {
		ioctl(ctx->fd_dev, AICFB_UPDATE_ALPHA_CONFIG, &ctx->ui_alpha);
		close(ctx->fd_dev);
		ctx->fd_dev = -1;
	}
	for (int i = 0; i < ctx->cam_num; i++) {
		if (ctx->rd[i].render) {
			aic_video_render_destroy(ctx->rd[i].render);
			ctx->rd[i].render = NULL;
		}
		ctx->rd[i].render_init = false;
	}
}

static int recorder_record_init(struct recorder_context *ctx)
{
	if (!ctx)
		return -1;
	ctx->config.dev_num = ctx->cam_num;
	for (int i = 0; i < CAM_DEV_NUM_MAX; i++) {
		ctx->record[i].last_idx = -1;
	}

	ctx->recorder = aic_recorder_create();
	if (!ctx->recorder) {
		loge("aic_recorder_create error");
		return -1;
	}
	if (aic_recorder_set_event_callback(ctx->recorder, ctx, event_handle)) {
		loge("set_event_callback error");
		goto fail;
	}
	if (aic_recorder_set_output_path(ctx->recorder, ctx->output_path)) {
		loge("set_output_path error");
		goto fail;
	}
	if (aic_recorder_set_buf_callback(ctx->recorder, giveback_buf)) {
		loge("set_buf_callback error");
		goto fail;
	}
	if (aic_recorder_init(ctx->recorder, &ctx->config)) {
		loge("aic_recorder_init error");
		goto fail;
	}
	if (aic_recorder_start(ctx->recorder)) {
		loge("aic_recorder_start error");
		goto fail;
	}

	return 0;

fail:
	aic_recorder_destroy(ctx->recorder);
	ctx->recorder = NULL;
	return -1;
}

static void render_buf_add(struct recorder_context *ctx, int dev_id, int index)
{
	struct recorder_record_data *rd = &ctx->record[dev_id];
	struct recorder_render_buf *rb = &rd->rbuf[index];

	if (rb->in_list)
		return;

	mpp_list_add_tail(&rb->list, &rd->render_list);
	rb->index = index;
	rb->in_list = true;
	rd->render_cnt++;
}

static void render_buf_del(struct recorder_context *ctx, int dev_id, int index)
{
	struct recorder_record_data *rd = &ctx->record[dev_id];
	struct recorder_render_buf *rb = &rd->rbuf[index];

	if (!rb->in_list)
		return;

	mpp_list_del(&rb->list);
	rb->in_list = false;
	rd->render_cnt--;
}

static void show_render_buf_list(struct recorder_context *ctx)
{
	struct recorder_render_buf *rb;
	struct recorder_record_data *rd;
	int i;

	printf("\n***********************Render buf list***************************\n");
	printf("\nRender:  count  lastid  rendid   buflist\n");
	for (i = 0; i < ctx->cam_num; i++) {
		rd = &ctx->record[i];
		printf("chn%d:   %5d  %6d  %6d   ", i, rd->render_cnt,
		       rd->last_idx, rd->render_idx);
		mpp_list_for_each_entry(rb, &rd->render_list, list)
			printf("%d ", rb->index);
		printf("\n");
	}
}

static void send_frame_record(struct recorder_context *ctx, int dev_id)
{
	struct recorder_cam_data *cam = &ctx->cam[dev_id];
	struct aic_recorder_frame *last_frame;
	struct aic_vin_buf buf = {0};
	int i, last_index, ret;

	if (ctx->cam_num > 1 && ctx->render_flag && ctx->layer_num == 1) {
		if (ctx->rd[dev_id].delay_commit == 1)
			return;
		for (i = 0; i < ctx->cam_num; i++) {
			last_index = ctx->record[i].last_idx;
			if (last_index < 0)
				continue;
			cam = &ctx->cam[i];
			last_frame = &ctx->record[i].frame[last_index];
			ret = aic_recorder_send_frame(ctx->recorder, last_frame);
			if (ret != 0) {
				logw("send frame cam%d-%d failed, ret:%d.",
						i, last_frame->mpp_frame.id, ret);
				buf.index = last_frame->mpp_frame.id;
				ctx->record[i].last_idx = last_index;
				aic_vin_put_frame(cam->vin, &buf);
			}
			render_buf_del(ctx, i, last_index);
			ctx->record[i].last_idx = ctx->record[i].render_idx;
		}
	} else {
		last_index = ctx->record[dev_id].last_idx;
		last_frame = &ctx->record[dev_id].frame[last_index];
		ret = aic_recorder_send_frame(ctx->recorder, last_frame);
		if (ret != 0) {
			logw("send frame cam%d-%d failed, ret:%d.",
					dev_id, last_frame->mpp_frame.id, ret);
			buf.index = last_frame->mpp_frame.id;
			aic_vin_put_frame(cam->vin, &buf);
		}
		render_buf_del(ctx, dev_id, last_index);
		ctx->record[dev_id].last_idx = ctx->record[dev_id].render_idx;
	}
}

static void do_recorder(struct recorder_context *ctx, struct recorder_cam_data *cam)
{
	struct aic_recorder_frame *cur_frame;
	struct mpp_frame *frame;
	int index, i, dev_id;
	struct aic_vin_buf buf;

	if (!ctx || !cam)
		return;

	if (aic_vin_get_frame(cam->vin, &buf) != 0) {
		logw("Cam%d: dequeue buf error, retry...", cam->dev_id);
		usleep(5000);
		return;
	}

	dev_id = cam->dev_id;
	index = buf.index;
	cur_frame = &ctx->record[dev_id].frame[index];
	frame = &cur_frame->mpp_frame;
	frame->id = index;
	cur_frame->dev_id = dev_id;
	frame->pts = buf.pts;
	frame->buf.buf_type = MPP_DMA_BUF_FD;
	if (cam->pix_fmt == MPP_FMT_NV12 || cam->pix_fmt == MPP_FMT_NV21) {
		frame->buf.size.width = MPP_ALIGN_UP(buf.width, 16);
		frame->buf.size.height = MPP_ALIGN_UP(buf.height, 16);
	} else {
		frame->buf.size.width = buf.width;
		frame->buf.size.height = buf.height;
	}
	frame->buf.crop_en = 1;
	frame->buf.crop.x = 0;
	frame->buf.crop.y = 0;
	frame->buf.crop.width = buf.width;
	frame->buf.crop.height = buf.height;
	frame->buf.stride[0] = buf.stride[0];
	frame->buf.stride[1] = buf.stride[1];
	frame->buf.stride[2] = 0;
	frame->buf.format = cam->pix_fmt;
	for (i = 0; i < buf.nplanes; i++) {
		frame->buf.fd[i] = buf.fd[i];
		cur_frame->vaddr[i] = buf.vaddr[i];
	}

	ctx->record[dev_id].render_idx = index;
	if (ctx->render_flag && ctx->rd[dev_id].render) {
		aic_video_render_rend(ctx->rd[dev_id].render, frame);
		render_buf_add(ctx, dev_id, index);
	}

	if (!ctx->record_flag) {
		render_buf_del(ctx, dev_id, index);
		aic_vin_put_frame(cam->vin, &buf);
		return;
	}

	/* send PREVIOUS frame to recorder, avoid osd overlay polluted the render frame */
	if (ctx->record[dev_id].last_idx >= 0) {
		send_frame_record(ctx, dev_id);
	} else {
		ctx->record[dev_id].last_idx = index;
	}
}

static void recorder_thread(void *arg)
{
	struct recorder_context *ctx = (struct recorder_context *)arg;
	struct timespec start_time = { 0 }, cur_time = { 0 };
	int i;

	for (i = 0; i < ctx->cam_num; i++) {
		if (aic_vin_start(ctx->cam[i].vin) < 0)
			return;
	}

	clock_gettime(CLOCK_REALTIME, &start_time);

	while (!ctx->recorder_stop) {
		clock_gettime(CLOCK_REALTIME, &cur_time);
		if (ctx->record_time <= (cur_time.tv_sec - start_time.tv_sec)) {
			ctx->recorder_stop = true;
			logd("recorder end time, stop.\n");
			break;
		}
		/* process all cameras in one thread */
		for (i = 0; i < ctx->cam_num; i++)
			do_recorder(ctx, &ctx->cam[i]);
	}
	logd("recorder_thread exit\n");
}


static void recorder_default_config(struct recorder_context *ctx)
{
	ctx->render_flag = false;
	ctx->record_flag = true;
	ctx->record_time = RECORDER_RECORD_TIME;
	ctx->cam_num = 1;
	ctx->vin_type = AIC_VIN_DVP;
	snprintf(ctx->output_path, sizeof(ctx->output_path), "%s", RECORDER_OUTPUT_PATH);

	ctx->config.file_duration = 60;
	ctx->config.file_num = 0;
	ctx->config.file_muxer_type = AIC_MUXER_TYPE_MP4;
	ctx->config.qfactor = 50;

	ctx->config.has_video = 1;
#ifdef AIC_VE_DRV_V10
	ctx->config.video_config.codec_type = MPP_CODEC_VIDEO_ENCODER_MJPEG;
#else
	ctx->config.video_config.codec_type = MPP_CODEC_VIDEO_ENCODER_H264;
#endif
	ctx->config.video_config.in_width = 1280;
	ctx->config.video_config.in_height = 720;
	ctx->config.video_config.out_width = 1280;
	ctx->config.video_config.out_height = 720;
	ctx->config.video_config.out_frame_rate = 25;
	ctx->config.video_config.out_bit_rate = 4 * 1024 * 1024;
	ctx->config.video_config.in_pix_fomat = MPP_FMT_NV12;

	ctx->config.has_audio = 0;
	ctx->config.audio_config.codec_type = MPP_CODEC_AUDIO_ENCODER_MP3;
	ctx->config.audio_config.in_samplerate = 32000;
	ctx->config.audio_config.in_channels = 1;
	ctx->config.audio_config.in_bits_per_sample = 16;
	ctx->config.audio_config.out_bitrate = 32000;
	ctx->config.audio_config.out_samplerate = 32000;
	ctx->config.audio_config.out_channels = 1;
	ctx->config.audio_config.out_bits_per_sample = 16;
}

static int recorder_osd_set(struct aic_recorder *recorder)
{
	char *text = "51'30'21.4:N, 0'07'39.5:E";
	struct aic_recorder_osd osd = { .id = 0, .enable = true,
					.x = 550, .y = 300, .text = text };
	aic_recorder_control(recorder, AIC_RECORDER_CMD_SET_OSD_TEXT, &osd);
	return 0;
}

static void set_debug_info(struct recorder_context *ctx)
{
	static int debug_en = 0;
	debug_en ^= 0x01;

	if (debug_en)
		show_render_buf_list(ctx);
	if (ctx->recorder)
		aic_recorder_control(ctx->recorder, AIC_RECORDER_CMD_SET_DEBUG_INFO,
				     &debug_en);
}

static void set_record(struct aic_recorder *recorder)
{
	char *user_data = "GPS: 51'30'21.4:N, 0'07'39.5:E";
	int lock = 1;

	if (!recorder)
		return;
	aic_recorder_control(recorder, AIC_RECORDER_CMD_SET_LOCK_RECORD, &lock);
	aic_recorder_control(recorder, AIC_RECORDER_CMD_SET_USER_RECORD_DATA, user_data);
}

static void print_records(struct aic_recorder_record *recs, int count)
{
	for (int i = 0; i < count; i++) {
		printf("  chn:%d  %s  size=%lld  dur=%ds  %s\n", recs[i].chn_id,
		       recs[i].file_path, (long long)recs[i].file_size,
		       recs[i].duration, recs[i].created_at);
	}
}

static void search_record(struct recorder_context *ctx, char chn_id)
{
	struct aic_recorder_record recs[10];
	struct aic_recorder_query q = { 0 };
	struct aic_recorder *recorder;
	char date[32] = { 0 };
	struct tm local_tm;
	int64_t size_mb;
	int count = 0;
	int mounted;

	recorder = ctx->recorder;
	if (!recorder || strlen(ctx->output_path) <= 0)
		return;

	if (chn_id >= ctx->cam_num)
		return;

	mounted = aic_storage_is_mounted(ctx->output_path);
	printf("CARD mounted: %d\n", mounted);
	size_mb = aic_storage_get_total_mb(ctx->output_path);
	printf("CARD capacity: %ld MB\n", size_mb);
	size_mb = aic_storage_get_free_mb(ctx->output_path);
	printf("CARD Free:     %ld MB\n", size_mb);
	size_mb = aic_storage_get_used_mb(ctx->output_path);
	printf("CARD Used:     %ld MB\n", size_mb);

	aic_recorder_control(recorder, AIC_RECORDER_CMD_GET_RECORD_COUNT, &count);
	printf("Record: count %d\n", count);

	q.max = 10;
	q.records = recs;
	q.count = 10;
	q.chn_id = chn_id;
	aic_recorder_control(recorder, AIC_RECORDER_CMD_GET_RECORD_LIST, &q);
	printf("Record: latest count %d\n", q.count);
	print_records(recs, q.count);

	mpp_get_local_tm(&local_tm);
	snprintf(date, sizeof(date), "%04d-%02d-%02d",
		 1900 + local_tm.tm_year, 1 + local_tm.tm_mon, local_tm.tm_mday);
	q.max = 10;
	q.records = recs;
	q.date = date;
	q.chn_id = chn_id;
	aic_recorder_control(recorder, AIC_RECORDER_CMD_GET_RECORD_COUNT_BY_DATE, &q);
	printf("Record: today (%s) count %d\n", date, q.count);
	aic_recorder_control(recorder, AIC_RECORDER_CMD_GET_RECORD_BY_DATE, &q);
	print_records(recs, q.count);

	aic_recorder_control(recorder, AIC_RECORDER_CMD_GET_LOCKED_COUNT, &count);
	printf("Locked: count %d\n", count);
	q.max = count < 10 ? count : 10;
	q.records = recs;
	q.count = 10;
	q.chn_id = chn_id;
	aic_recorder_control(recorder, AIC_RECORDER_CMD_GET_LOCKED_LIST, &q);
	print_records(recs, q.count);
}

static void print_pictures(struct aic_recorder_picture *pics, int count)
{
	for (int i = 0; i < count; i++) {
		printf("  chn:%d  %s  size=%lld  %s\n", pics[i].chn_id,
		       pics[i].file_path, (long long)pics[i].file_size,
		       pics[i].created_at);
	}
}

static void search_picture(struct recorder_context *ctx, int chn_id)
{
	struct aic_recorder_picture pics[10];
	struct aic_recorder_query q = { 0 };
	struct aic_recorder *recorder;
	struct tm local_tm;
	char date[64];
	int count = 0;

	recorder = ctx->recorder;
	if (!recorder || strlen(ctx->output_path) <= 0)
		return;
	if (chn_id >= ctx->cam_num)
		return;

	aic_recorder_control(recorder, AIC_RECORDER_CMD_GET_PICTURE_COUNT, &count);
	printf("Picture: count %d\n", count);

	q.max = 10;
	q.chn_id = chn_id;
	q.pictures = pics;
	aic_recorder_control(recorder, AIC_RECORDER_CMD_GET_PICTURE_LIST, &q);
	printf("Picture: latest count %d\n", q.count);
	print_pictures(pics, q.count);

	mpp_get_local_tm(&local_tm);
	snprintf(date, sizeof(date), "%04d-%02d-%02d",
		 1900 + local_tm.tm_year, 1 + local_tm.tm_mon, local_tm.tm_mday);

	q.max = 10;
	q.chn_id = chn_id;
	q.pictures = pics;
	q.date = date;
	aic_recorder_control(recorder, AIC_RECORDER_CMD_GET_PICTURE_COUNT_BY_DATE, &q);
	printf("Picture: today (%s) count %d\n", date, q.count);
	aic_recorder_control(recorder, AIC_RECORDER_CMD_GET_PICTURE_BY_DATE, &q);
	print_pictures(pics, q.count);
}

static void switch_duration(struct aic_recorder *recorder)
{
	int max_duaration = 0;
	if (!recorder)
		return;

	max_duaration = (random() % 5 + 1) * 60;
	printf("set max duration %d.\n", max_duaration);
	aic_recorder_control(recorder, AIC_RECORDER_CMD_SET_RECORD_DURATION, &max_duaration);
}

static int process_command(struct recorder_context *ctx, const char *msg)
{
	char cmd;
	const char *value = NULL;

	if (!ctx || !msg)
		return -1;

	cmd = msg[0];

	if (msg[1] == ' ')
		value = &msg[2];
	else if (msg[1] != '\0')
		value = &msg[1];

	switch (cmd) {
	case 's':
		aic_recorder_snapshot(ctx->recorder);
		break;
	case 'o':
		recorder_osd_set(ctx->recorder);
		break;
	case 'i':
		set_debug_info(ctx);
		break;
	case 'r':
		if (value)
			search_record(ctx, value[0] - '0');
		else
			search_record(ctx, 0);
		break;
	case 'p':
		if (value)
			search_picture(ctx, value[0] - '0');
		else
			search_picture(ctx, 0);
		break;
	case 'l':
		set_record(ctx->recorder);
		break;
	case 'd':
		switch_duration(ctx->recorder);
		break;
	default:
		loge("Unknown cmd: %c, value: %s.", cmd, value ? value : "null");
		break;
	}
	return 0;
}

static int create_msgq(struct recorder_context *ctx)
{
	ctx->msqid = msgget(RECORDER_MSG_KEY, IPC_CREAT | 0644);
	if (ctx->msqid < 0) {
		loge("msgget failed: %s", strerror(errno));
		return -1;
	}
	return 0;
}

int main(int argc, char *argv[])
{
	struct recorder_context *ctx = NULL;
	struct recorder_msg rmsg;
	int ret = 0;

	ctx = mpp_alloc(sizeof(struct recorder_context));
	if (!ctx) {
		loge("malloc error");
		return -1;
	}
	memset(ctx, 0x00, sizeof(struct recorder_context));
	ctx->msqid = -1;
	ctx->cam_num = 0;
	recorder_default_config(ctx);
	if (parse_options(ctx, argc, argv))
		goto _exit;
	g_recorder_ctx = ctx;

	/* init cameras */
	if (recorder_cam_init(ctx)) {
		loge("cam init failed");
		goto _exit;
	}
	logd("Initialized %d camera(s)\n", ctx->cam_num);

	/* update config from first camera */
	ctx->config.video_config.in_width = ctx->cam[0].w;
	ctx->config.video_config.in_height = ctx->cam[0].h;
	ctx->config.video_config.out_width = ctx->cam[0].w;
	ctx->config.video_config.out_height = ctx->cam[0].h;
	ctx->config.video_config.out_frame_rate = ctx->cam[0].framerate;
	ctx->config.has_audio = ctx->audio_enable;

	/* init render */
	if (ctx->render_flag) {
		if (recorder_render_init(ctx))
			goto _exit;
	}

	/* init recorder */
	if (ctx->record_flag) {
		if (recorder_record_init(ctx))
			goto _exit;
	}

	/* start capture thread */
	ctx->thread_rec = mpp_thread_create("rec", 0, 0, recorder_thread, ctx);
	if (!ctx->thread_rec) {
		loge("create recorder_thread failed");
		goto _exit;
	}

	/* create message queue for IPC */
	if (create_msgq(ctx))
		goto _exit;

	while (!ctx->recorder_stop) {
		ret = msgrcv(ctx->msqid, &rmsg, sizeof(rmsg.mtext), 1, 0);
		if (ret > 0) {
			if (rmsg.mtext[0] == 'e') {
				logd("app want to exit");
				ctx->recorder_stop = true;
				break;
			}
			process_command(ctx, rmsg.mtext);
		} else if (errno == EINTR) {
			continue;
		} else {
			usleep(100000);
		}
	}

	logd("record over.");

_exit:
	if (ctx) {
		if (ctx->thread_rec)
			mpp_thread_delete(ctx->thread_rec);
		if (ctx->recorder) {
			aic_recorder_stop(ctx->recorder);
			aic_recorder_destroy(ctx->recorder);
			ctx->recorder = NULL;
		}
		recorder_cam_deinit(ctx);
		recorder_render_deinit(ctx);

		if (ctx->msqid >= 0)
			msgctl(ctx->msqid, IPC_RMID, NULL);
		mpp_free(ctx);
	}

	return ret;
}
