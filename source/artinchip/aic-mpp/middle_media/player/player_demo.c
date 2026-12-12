/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <jun.ma@artinchip.com>
 *  Desc: player_demo
 */

#include <string.h>
#include <malloc.h>
#include <stddef.h>
#include <stdlib.h>
#include <stdlib.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <signal.h>
#include <errno.h>
#include <dirent.h>
#include <inttypes.h>
#include <sys/msg.h>
#include <video/artinchip_fb.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/time.h>
#define LOG_DEBUG

#include "mpp_dec_type.h"
#include "mpp_list.h"
#include "mpp_log.h"
#include "mpp_mem.h"
#include "aic_message.h"
#include "aic_player.h"
#include "aic_thumbnail.h"
#include "test/player_thumbnail.h"

#define PLAYER_DEMO_FILE_MAX_NUM 128
#define PLAYER_DEMO_FILE_PATH_MAX_LEN 1024
#define BUFFER_LEN 32
#define SUPPORT_FILE_SUFFIX_TYPE_NUM 12
/* Total directory levels to scan, counting the top-level path as level 1. */
#define PLAYER_DEMO_SCAN_MAX_DEPTH 2
#define PLAYER_MSG_KEY    0x504C4159  /* "PLAY" */

/*
 * Display policy when the video is smaller than the screen:
 *   1 - keep the original size and center it (no upscaling)
 *   0 - always scale proportionally to fit the screen (upscale if smaller)
 */
#define PLAYER_DISP_NO_UPSCALE    0

struct player_msg {
	long mtype;
	char mtext[BUFFER_LEN];
};

struct file_list {
	char dir_path[PLAYER_DEMO_FILE_PATH_MAX_LEN];
	char file_path[PLAYER_DEMO_FILE_MAX_NUM][PLAYER_DEMO_FILE_PATH_MAX_LEN];
	int file_num;
};

struct video_player_ctx {
	struct aic_player *player;
	struct file_list  files;
	struct aic_capture_info	capture_info;
	int volume;
	int loop_num;
	int rotate;
	int dynamic_rot_flag;
	int alpha_value;
	int player_end;
	int play_error;		/* set when playback stopped due to a fatal error */
	int random_seek;
	int play_thumbnail_time;
	int verbose;
	struct av_media_info media_info;
	int current_track_id;
	int msqid;
	int frame_cnt;
	struct timeval fps_start;
	int err_log_en;
};

char *file_suffix[SUPPORT_FILE_SUFFIX_TYPE_NUM] =
	{".h264", ".264", ".mp4", ".mp3", ".avi", ".mkv", ".ts", ".flv", ".m3u8", ".m3u", ".mpg", ".mpeg"};


static void print_help(const char* prog)
{
	printf("name: %s\n", prog);
	printf("Compile time: %s\n", __TIME__);
	printf("Usage: player_demo [options]:\n"
		"\t-i\t\t\tinput stream file name or URL\n"
		"\t-t\t\t\tdirectory of test files (local only)\n"
		"\t-l\t\t\tloop number\n"
		"\t-c\t\t\tsave capture file path,default /mnt/video/capture.jpg \n"
		"\t-W\t\t\tcapture width\n"
		"\t-H\t\t\tcapture height\n"
		"\t-r\t\t\trotate 0|90|180|270\n"
		"\t-T\t\t\tdisplay thumbnail x s\n"
		"\t-a\t\t\tset ui alpha\n"
		"\t-s\t\t\trandom seek\n"
		"\t-v\t\t\tverbose: show more debug info\n"
		"\t-e\t\t\tlog component errors\n"
		"\t-h\t\t\thelp\n\n"
		"Local file examples:\n"
		"  player_demo -i /mnt/video/test.mp4 \n"
		"  player_demo -i /mnt/video/test.mp4 -l 3 \n"
		"  player_demo -t /mnt/video \n"
		"  player_demo -t /mnt/video -l 3 \n"
		"Network stream examples:\n"
		"  player_demo -i http://192.168.1.100/video.mp4\n"
		"  player_demo -i http://192.168.1.100/stream.ts\n"
		"  player_demo -i http://192.168.1.100/playlist.m3u8\n"
		"  player_demo -i https://example.com/live.m3u8\n\n");
}

/*
 * Decide whether a directory entry is a sub-directory.
 *
 * Prefer dirent.d_type (no extra syscall); many filesystems fill it in.
 * Fall back to stat() only when the filesystem reports DT_UNKNOWN.
 * If neither is available, treat the entry as a non-directory so it still
 * goes through the suffix match below -- safe since directory names rarely
 * carry a media suffix.
 */
static int entry_is_dir(const struct dirent *entry, const char *sub_path)
{
	struct stat st;

	if (entry->d_type != DT_UNKNOWN)
		return entry->d_type == DT_DIR;

	return stat(sub_path, &st) == 0 && S_ISDIR(st.st_mode);
}

/*
 * remaining_depth is the budget of sub-directory levels still allowed to be
 * descended into; it decrements on each level and stops at 0.
 */
static int read_dir_recursive(const char *path, struct file_list *files,
			      int remaining_depth)
{
	char* ptr = NULL;
	struct dirent* dir_file;
	char sub_path[PLAYER_DEMO_FILE_PATH_MAX_LEN];
	int i = 0;

	DIR* dir = opendir(path);
	if (dir == NULL) {
		loge("read dir failed: %s", path);
		return -1;
	}

	while((dir_file = readdir(dir))) {
		if (strncmp(dir_file->d_name, ".", 1) == 0 || strncmp(dir_file->d_name, "..", 2) == 0)
			continue;

		snprintf(sub_path, PLAYER_DEMO_FILE_PATH_MAX_LEN - 1,
			"%s/%s", path, dir_file->d_name);

		if (entry_is_dir(dir_file, sub_path)) {
			if (remaining_depth > 0)
				read_dir_recursive(sub_path, files, remaining_depth - 1);
			if (files->file_num >= PLAYER_DEMO_FILE_MAX_NUM)
				break;
			continue;
		}

		ptr = strrchr(dir_file->d_name, '.');
		if (ptr == NULL)
			continue;
		for (i = 0; i < SUPPORT_FILE_SUFFIX_TYPE_NUM; i++) {
			if (strncasecmp(ptr, file_suffix[i], 16) == 0) {
				break;
			}
		}
		if (i == SUPPORT_FILE_SUFFIX_TYPE_NUM)
			continue;

		snprintf(files->file_path[files->file_num],
			PLAYER_DEMO_FILE_PATH_MAX_LEN - 1,
			"%s/%s", path, dir_file->d_name);

		logd("  %d. %s", files->file_num + 1, files->file_path[files->file_num]);
		files->file_num++;

		if (files->file_num >= PLAYER_DEMO_FILE_MAX_NUM)
			break;
	}
	closedir(dir);
	return 0;
}

static int read_dir(char* path, struct file_list *files)
{
	if (!path || !files)
		return -1;

	snprintf(files->dir_path, PLAYER_DEMO_FILE_PATH_MAX_LEN - 1, "%s", path);

	logd("Scan play list in %s (max depth %d):", path, PLAYER_DEMO_SCAN_MAX_DEPTH);

	/* Top level is always scanned; allow descending MAX_DEPTH-1 more levels. */
	return read_dir_recursive(path, files, PLAYER_DEMO_SCAN_MAX_DEPTH - 1);
}

#define FPS_STAT_FRAME_INTERVAL 1000

/* Reference: test-common/sample_base.h timeval_diff()/show_fps() */
static double player_timeval_diff(struct timeval *start, struct timeval *end)
{
	double diff;

	if (end->tv_usec < start->tv_usec) {
		diff = (double)(1000000 + end->tv_usec - start->tv_usec) / 1000000;
		diff += end->tv_sec - 1 - start->tv_sec;
	} else {
		diff = (double)(end->tv_usec - start->tv_usec) / 1000000;
		diff += end->tv_sec - start->tv_sec;
	}
	return diff;
}

/* Report the frame rate measured over the frames counted so far, then reset.
 * Called every FPS_STAT_FRAME_INTERVAL frames, and also forced at play end so
 * short files (fewer frames than the interval) still get reported. */
static void show_video_fps(struct video_player_ctx *ctx)
{
	struct timeval now;
	double diff;

	if (!ctx->verbose)
		return;

	if (ctx->frame_cnt <= 0)
		return;

	gettimeofday(&now, NULL);
	diff = player_timeval_diff(&ctx->fps_start, &now);
	if (diff > 0)
		logd("Video frame rate: %.1f, frame %d / %.1f seconds",
			ctx->frame_cnt / diff, ctx->frame_cnt, diff);
	ctx->fps_start = now;
	ctx->frame_cnt = 0;
}

/* Called on each rendered video frame to accumulate the frame count. */
static void show_fps_stat(struct video_player_ctx *ctx)
{
	ctx->frame_cnt++;
	if (ctx->frame_cnt >= FPS_STAT_FRAME_INTERVAL)
		show_video_fps(ctx);
}

s32 event_handle(void* app_data,s32 event,s32 data1,s32 data2)
{
	int ret = 0;
	struct video_player_ctx *ctx = (struct video_player_ctx *)app_data;
	switch (event) {
		case AIC_PLAYER_EVENT_PLAY_END:
			ctx->player_end = 1;
			logd("g_player_end\n");
			break;
		case AIC_PLAYER_EVENT_ERROR:
			ctx->player_end = 1;
			ctx->play_error = 1;
			loge("g_player_error (fatal error %d)\n", data1);
			break;
		case AIC_PLAYER_EVENT_PLAY_TIME:
			break;
		case AIC_PLAYER_EVENT_VIDEO_FRAME:
			show_fps_stat(ctx);
			break;
		default:
			break;
	}
	return ret;
}

static int set_volume(struct video_player_ctx *player_ctx,int volume)
{
	struct video_player_ctx *ctx = player_ctx;
	if (volume < 0) {
		volume = 0;
	} else if (volume > 100) {
		volume = 100;
	}
	logd("Set audio volume: %d",volume);
	return aic_player_set_volum(ctx->player,volume);
}

static int do_seek(struct video_player_ctx *player_ctx,int forward)
{
	s64 pos;
	struct video_player_ctx *ctx = player_ctx;

	pos = aic_player_get_play_time(ctx->player);
	if (pos == -1) {
		loge("aic_player_get_play_time error!\n");
		return -1;
	}
	if (forward == 1) {
		pos += 8*1000*1000;//+8s
	} else {
		pos -= 8*1000*1000;//-8s
	}

	if (pos < 0) {
		pos = 0;
	} else if (pos < ctx->media_info.duration) {

	} else {
		pos = ctx->media_info.duration;
	}

	if (aic_player_seek(ctx->player,pos) != 0) {
		loge("aic_player_seek error!\n");
		return -1;
	}
	logd("aic_player_seek ok\n");
	return 0;
}

static int do_seek_random(struct video_player_ctx *player_ctx)
{
	struct video_player_ctx *ctx = player_ctx;
	static unsigned int count = 0;
	s64 pos;

	if (count++ % 10 != 0)
		return 0;

	if (ctx->media_info.duration <= 0) {
		logw("duration is 0, cannot random seek");
		return -1;
	}

	pos = aic_player_get_play_time(ctx->player);
	if (pos == -1) {
		loge("aic_player_get_play_time error!\n");
		return -1;
	}

	pos = random() % ctx->media_info.duration;

	if (pos < 0) {
		pos = 0;
	} else if (pos > ctx->media_info.duration) {
		pos = ctx->media_info.duration;
	}

	if (aic_player_seek(ctx->player, pos) != 0) {
		loge("aic_player_seek error!\n");
		return -1;
	}
	logd("do_seek_random "FMT_d64" ok\n", pos);
	return 0;
}


/*
 * Calculate the display rectangle that scales the video proportionally
 * (aspect-fit) and centers it on the screen. A single scale factor is used:
 * the video is divided by the larger of the width/height ratios, so it fits
 * inside the screen without being stretched or cropped.
 *
 * @video_w/@video_h:   video source size
 * @screen_w/@screen_h: screen size
 * @rotate_angle:       rotation in degrees (0/90/180/270), 90/270 swaps size
 * @disp_rect:          output display rectangle
 */
static void calc_disp_rect(int video_w, int video_h, int screen_w, int screen_h,
			   int rotate_angle, struct mpp_rect *disp_rect)
{
	float scale_w, scale_h, scale;

	/* Rotation by 90/270 degrees swaps the displayed width and height */
	if ((((rotate_angle % 360) / 90) % 2) == 1) {
		int tmp = video_w;
		video_w = video_h;
		video_h = tmp;
	}

	if (video_w <= 0 || video_h <= 0 || screen_w <= 0 || screen_h <= 0) {
		/* Invalid size, fall back to full screen */
		disp_rect->x = 0;
		disp_rect->y = 0;
		disp_rect->width = screen_w;
		disp_rect->height = screen_h;
		return;
	}

#if PLAYER_DISP_NO_UPSCALE
	/* Case 1. Video smaller than screen: keep original size, center it */
	if ((video_w < screen_w) && (video_h < screen_h)) {
		disp_rect->width = video_w;
		disp_rect->height = video_h;
		disp_rect->x = (screen_w - video_w) / 2;
		disp_rect->y = (screen_h - video_h) / 2;
		return;
	}
#endif

	/* Case 2. Scale proportionally the video to fit the screen, then center it */
	scale_w = (float)video_w / (float)screen_w;
	scale_h = (float)video_h / (float)screen_h;
	scale = (scale_w > scale_h) ? scale_w : scale_h;

	disp_rect->width  = (int)((float)video_w / scale + 0.5f);
	disp_rect->height = (int)((float)video_h / scale + 0.5f);
	disp_rect->x = (screen_w - disp_rect->width) / 2;
	disp_rect->y = (screen_h - disp_rect->height) / 2;
}

static int do_rotation(struct video_player_ctx *player_ctx)
{
	struct video_player_ctx *ctx = player_ctx;
	struct mpp_size screen_size;
	struct mpp_rect disp_rect;
	int rotate = 0;
	int ret = 0;

	rotate = (ctx->rotate + 90) % 360;
	aic_player_set_rotation(ctx->player, rotate / 90);
	ret = aic_player_get_screen_size(ctx->player, &screen_size);
	if (ret != 0) {
		loge("aic_player_get_screen_size error!\n");
		return -1;
	}
	ctx->rotate = rotate;
	calc_disp_rect(ctx->media_info.video_stream.width, ctx->media_info.video_stream.height,
		screen_size.width, screen_size.height, ctx->rotate, &disp_rect);
	logd("Video output: %d x %d -> [%d, %d] %d x %d, rotate %d",
		ctx->media_info.video_stream.width, ctx->media_info.video_stream.height,
		disp_rect.x, disp_rect.y, disp_rect.width, disp_rect.height, ctx->rotate);
	ret = aic_player_set_disp_rect(ctx->player, &disp_rect);
	if (ret != 0) {
		loge("aic_player_set_disp_rect error\n");
		return -1;
	}
	return 0;
}

static void set_debug_info(struct video_player_ctx *player_ctx)
{
	struct video_player_ctx *ctx = player_ctx;
	static int debug_en = 0;
	debug_en ^= 0x01;
	aic_player_control(ctx->player, AIC_PLAYER_CMD_SET_DEBUG_INFO, &debug_en);
}

static int start_play(struct video_player_ctx *player_ctx)
{
	struct video_player_ctx *ctx = player_ctx;
	static struct av_media_info media_info;
	struct mpp_size screen_size;
	struct mpp_rect disp_rect;
	int ret = -1, rotate;

	ret = aic_player_start(ctx->player);
	if (ret != 0) {
		loge("aic_player_start error!\n");
		return -1;
	}

	ret =  aic_player_get_media_info(ctx->player, &media_info);
	if (ret != 0) {
		loge("aic_player_get_media_info error!\n");
		return -1;
	}
	ctx->media_info = media_info;
	ctx->current_track_id = 0;

	if (ctx->verbose)
		aic_player_control(ctx->player, AIC_PLAYER_CMD_SHOW_MEDIA_INFO, NULL);
	if (ctx->dynamic_rot_flag)
		aic_player_control(ctx->player, AIC_PLAYER_CMD_SET_DYNAMIC_ROTATE,
			&ctx->dynamic_rot_flag);

	if (media_info.has_video) {
		ret = aic_player_get_screen_size(ctx->player, &screen_size);
		if (ret != 0) {
			loge("aic_player_get_screen_size error!\n");
			return -1;
		}
		calc_disp_rect(media_info.video_stream.width, media_info.video_stream.height,
			screen_size.width, screen_size.height, ctx->rotate, &disp_rect);
		logd("Video output: %d x %d -> [%d, %d] %d x %d, rotate %d",
			media_info.video_stream.width, media_info.video_stream.height,
			disp_rect.x, disp_rect.y, disp_rect.width, disp_rect.height, ctx->rotate);
		ret = aic_player_set_disp_rect(ctx->player, &disp_rect);
		if (ret != 0) {
			loge("aic_player_set_disp_rect error\n");
			return -1;
		}

		rotate = (ctx->rotate % 360) / 90;
		ret = aic_player_set_rotation(ctx->player, rotate);
		if (ret != 0) {
			loge("aic_player_set_rotation %d error\n", rotate);
			return -1;
		}
	}

	if (media_info.has_audio) {
		ret = set_volume(ctx, ctx->volume);
		if (ret != 0) {
			loge("set_volume error!\n");
			return -1;
		}
	}

	ret = aic_player_play(ctx->player);
	if (ret != 0) {
		loge("aic_player_play error!\n");
		return -1;
	}
	if (media_info.has_video) {
		ctx->frame_cnt = 0;
		gettimeofday(&ctx->fps_start, NULL);
	}

	return 0;
}

static int parse_options(struct video_player_ctx *player_ctx,int cnt,char**options)
{
	int argc = cnt;
	char **argv = options;
	struct video_player_ctx *ctx = player_ctx;
	int opt;

	if (!ctx || argc == 0 || !argv) {
		loge("para error !!!");
		return -1;
	}

	//set default capture_info
	ctx->capture_info.file_path = mpp_alloc(PLAYER_DEMO_FILE_PATH_MAX_LEN);
	if (!ctx->capture_info.file_path) {
		loge("mpp_alloc error !!!");
		return -1;
	}
	memset(ctx->capture_info.file_path, 0, PLAYER_DEMO_FILE_PATH_MAX_LEN);
	strncpy((char *)ctx->capture_info.file_path, "/mnt/video/capture.jpg",
		PLAYER_DEMO_FILE_PATH_MAX_LEN - 1);
	ctx->capture_info.width = 1024;
	ctx->capture_info.height = 600;
	ctx->capture_info.quality = 90;
	//set default alpha_value, loop_num, volume
	ctx->alpha_value = 0;
	ctx->loop_num = 1;
	ctx->volume = 65;
	ctx->player_end = 0;
	ctx->rotate = 0;
	ctx->dynamic_rot_flag = 0;
	ctx->err_log_en = 0;

	optind = 1;
	while (1) {
		opt = getopt(argc, argv, "i:t:l:r:c:W:H:q:a:T:sveh");
		if (opt == -1) {
			break;
		}
		switch (opt) {
		case 'i':
			strncpy(ctx->files.file_path[0], optarg, PLAYER_DEMO_FILE_PATH_MAX_LEN - 1);
			ctx->files.file_path[0][PLAYER_DEMO_FILE_PATH_MAX_LEN - 1] = '\0';
			ctx->files.file_num = 1;
			logd("path: %s",  ctx->files.file_path[0]);
			break;
		case 'l':
			ctx->loop_num = atoi(optarg);
			break;
		case 'r':
			ctx->rotate = atoi(optarg);
			ctx->dynamic_rot_flag = 1;
			break;
		case 't':
			read_dir(optarg, &ctx->files);
			break;
		case 'c':
			memset(ctx->capture_info.file_path, 0x00, PLAYER_DEMO_FILE_PATH_MAX_LEN);
			strncpy((char*)ctx->capture_info.file_path, optarg,
				PLAYER_DEMO_FILE_PATH_MAX_LEN - 1);
			logd("capture path: %s", ctx->capture_info.file_path);
			break;
		case 'W':
			ctx->capture_info.width = atoi(optarg);
			break;
		case 'H':
			ctx->capture_info.height = atoi(optarg);
			break;
		case 'T':
			ctx->play_thumbnail_time = atoi(optarg);
			logd("play thumbnail %ds.\n", ctx->play_thumbnail_time);
			break;
		case 'q':
			ctx->capture_info.quality = atoi(optarg);
			break;
		case 'a':
			ctx->alpha_value = atoi(optarg);
			printf("alpha_value:%d\n", ctx->alpha_value);
			break;
		case 's':
			ctx->random_seek = 1;
			break;
		case 'v':
			ctx->verbose = 1;
			break;
		case 'e':
			ctx->err_log_en = 1;
			break;
		case 'h':
			print_help(argv[0]);
			exit(0);
		default:
			break;
		}
	}
	if (ctx->files.file_num == 0) {
		print_help(argv[0]);
		if (ctx->capture_info.file_path) {
			mpp_free(ctx->capture_info.file_path);
			ctx->capture_info.file_path = NULL;
		}
		return -1;
	}
	return 0;
}

static int process_command(struct video_player_ctx *player_ctx, const char *msg)
{
	struct video_player_ctx *ctx = player_ctx;
	char cmd;
	int ret = 0;

	if (!ctx || !msg)
		return -1;

	cmd = msg[0];

	if (cmd == 0x20) {
		ret = aic_player_pause(ctx->player);
	} else if (cmd == '-') {
		ctx->volume -= 5;
		ret = set_volume(ctx, ctx->volume);
	} else if (cmd == '+') {
		ctx->volume += 5;
		ret = set_volume(ctx, ctx->volume);
	} else if (cmd == 'm') {
		ret = aic_player_set_mute(ctx->player);
	} else if (cmd == 'c') {
		ret = aic_player_capture(ctx->player, &ctx->capture_info);
	} else if (cmd == 'f') {
		ret = do_seek(ctx, 1);
	} else if (cmd == 'b') {
		ret = do_seek(ctx, 0);
	} else if (cmd == 'z') {
		ret = aic_player_seek(ctx->player, 0);
	} else if (cmd == 'r') {
		ret = do_rotation(ctx);
	} else if (cmd == 'i') {
		set_debug_info(ctx);
	}
	return ret;
}


static int player_demo_prepare_stop(struct video_player_ctx *ctx, int force_stop,
					int loop_idx, int file_num)
{
	int enable = 0;

	/*force stop need set render delay disable*/
	if (force_stop && (ctx->loop_num > 1 || ctx->files.file_num > 1)) {
		enable = 0;
		aic_player_control(ctx->player, AIC_PLAYER_CMD_SET_VIDEO_RENDER_KEEP_LAST_FRAME, &enable);
		return 0;
	}

	/*check the final play file then set render delay disable*/
	if ((ctx->loop_num > 1) && (ctx->files.file_num > 1)) {
		if ((loop_idx == ctx->loop_num - 1) && (file_num == ctx->files.file_num -1)) {
			enable = 0;
			aic_player_control(ctx->player, AIC_PLAYER_CMD_SET_VIDEO_RENDER_KEEP_LAST_FRAME, &enable);
		}
	} else if ((ctx->loop_num > 1) && (loop_idx == ctx->loop_num - 1)) {
		enable = 0;
		aic_player_control(ctx->player, AIC_PLAYER_CMD_SET_VIDEO_RENDER_KEEP_LAST_FRAME, &enable);
	} else if ((ctx->files.file_num > 1) && (file_num == ctx->files.file_num - 1)) {
		enable = 0;
		aic_player_control(ctx->player, AIC_PLAYER_CMD_SET_VIDEO_RENDER_KEEP_LAST_FRAME, &enable);
	}
	return 0;
}

static int create_msgq(struct video_player_ctx *ctx)
{
	ctx->msqid = msgget(PLAYER_MSG_KEY, IPC_CREAT | 0644);
	if (ctx->msqid < 0) {
		loge("msgget failed: %s", strerror(errno));
		return -1;
	}
	return 0;
}

/* Fill buf (>= 20 bytes) with local time as "YYYY-MM-DD HH:MM:SS". */
static const char *get_time_str(char *buf, size_t len)
{
	struct timeval tv;
	struct tm tm;

	gettimeofday(&tv, NULL);
	localtime_r(&tv.tv_sec, &tm);
	strftime(buf, len, "%Y-%m-%d %H:%M:%S", &tm);
	return buf;
}

/*
 * Play one file (set_uri -> prepare -> start -> wait for end/IPC msg) and
 * drain the runtime message queue for it.
 *
 * @ctx:       player context
 * @loop_idx:  current loop iteration index (for logging & prepare_stop)
 * @file_idx:  in/out index into ctx->files.file_path[]. Updated in place for
 *             the 'u' (previous file) command so the caller's for-loop
 *             increment stays consistent with the original inline behavior.
 * @exit_flag: set to 1 when the whole playback should stop immediately
 *             (fatal error or 'e' command), 0 otherwise.
 *
 * Return 0 on success (normal end / next / prev file requested), <0 on fatal
 * error. Caller should check *exit_flag after return.
 */
static int play_one_file(struct video_player_ctx *ctx, int loop_idx, int *file_idx,
			 int *exit_flag)
{
	struct player_msg rmsg;
	char tbuf[32];
	int ret = 0;

	printf("\n");
	logd("[%s] [loop %d/%d] File %d/%d: %s ...\n",
		 get_time_str(tbuf, sizeof(tbuf)),
		 loop_idx + 1, ctx->loop_num, *file_idx + 1, ctx->files.file_num,
		 ctx->files.file_path[*file_idx]);

	ctx->player_end = 0;
	ctx->play_error = 0;
	if (aic_player_set_uri(ctx->player, ctx->files.file_path[*file_idx])) {
		loge("aic_player_set_uri error!\n");
		player_demo_prepare_stop(ctx, 0, loop_idx, *file_idx);
		aic_player_stop(ctx->player);
		*exit_flag = 1;
		return -1;
	}

	if (aic_player_prepare_sync(ctx->player)) {
		player_demo_prepare_stop(ctx, 0, loop_idx, *file_idx);
		loge("aic_player_prepare error!\n");
		aic_player_stop(ctx->player);
		*exit_flag = 1;
		return -1;
	}

	if (start_play(ctx) != 0) {
		loge("start_play error!\n");
		player_demo_prepare_stop(ctx, 0, loop_idx, *file_idx);
		aic_player_stop(ctx->player);
		*exit_flag = 1;
		return -1;
	}

	while (1) {
		if (ctx->player_end == 1) {
			logd("play file:%s end!\n", ctx->files.file_path[*file_idx]);
			player_demo_prepare_stop(ctx, 0, loop_idx, *file_idx);
			ret = aic_player_stop(ctx->player);
			ctx->player_end = 0;
			if (ret < 0) {
				loge("aic_player_stop error, stop playback\n");
				*exit_flag = 1;
				return ret;
			}
			if (ctx->play_error) {
				loge("fatal playback error, stop looping\n");
				*exit_flag = 1;
				return 0;
			}
			break;
		}
		ret = msgrcv(ctx->msqid, &rmsg, sizeof(rmsg.mtext), 1, IPC_NOWAIT);
		if (ret > 0) {
			char cmd = rmsg.mtext[0];

			if (cmd == 'u' || cmd == 'd' || cmd == 'e') {
				if (cmd == 'u') {
					*file_idx -= 2;
					if (*file_idx < -1)
						*file_idx = -1;
				} else {
					player_demo_prepare_stop(ctx, cmd == 'e' ? 1 : 0,
							     loop_idx, *file_idx);
				}
				aic_player_stop(ctx->player);
				if (cmd == 'e') {
					*exit_flag = 1;
					return 0;
				}
				/* 'u'/'d': switch file, skip process_command */
				break;
			}
			if (cmd == 's') {
				int current_track_id = ctx->current_track_id + 1;

				if (current_track_id >= ctx->media_info.audio_track_count)
					current_track_id = 0;
				aic_player_switch_track(ctx->player, current_track_id);
				ctx->current_track_id = current_track_id;
			}
			process_command(ctx, rmsg.mtext);
		} else {
			if (ctx->random_seek)
				do_seek_random(ctx);

			usleep(1000 * 1000);
		}
	}

	/* Force to report frame rate: short files may never reach the interval */
	show_video_fps(ctx);
	return 0;
}

static int play_loop(struct video_player_ctx *ctx)
{
	int i, j, enable, ret = 0;
	int exit_flag = 0;

	if (ctx->loop_num > 1 || ctx->files.file_num > 1) {
		enable = 1;
		aic_player_control(ctx->player, AIC_PLAYER_CMD_SET_VIDEO_RENDER_KEEP_LAST_FRAME, &enable);
	}

	if (ctx->err_log_en) {
		enable = ctx->err_log_en;
		aic_player_control(ctx->player, AIC_PLAYER_CMD_SET_ERR_LOG, &enable);
	}

	for (i = 0; i < ctx->loop_num && !exit_flag; i++) {
		for (j = 0; j < ctx->files.file_num && !exit_flag; j++)
			ret = play_one_file(ctx, i, &j, &exit_flag);
	}

    return ret;
}

int main(int argc, char *argv[])
{
	struct aicfb_alpha_config alpha_bak = {0};
	struct aicfb_alpha_config alpha = {0};
	struct video_player_ctx *ctx = NULL;
	static int fd_dev;

	ctx = mpp_alloc(sizeof(struct video_player_ctx));
	if (!ctx) {
		loge("mpp_alloc fail!!!");
		return -1;
	}
	memset(ctx, 0x00, sizeof(struct video_player_ctx));
	ctx->msqid = -1;

	if (parse_options(ctx, argc, argv)) {
		loge("parse_options fail!!!\n");
		goto _EXIT_;
	}

	fd_dev = open("/dev/fb0", O_RDWR);
	if (fd_dev < 0) {
		loge("open /dev/fb0 fail!!!\n");
		goto _EXIT_;
	}
	//stroe alpha
	alpha_bak.layer_id = AICFB_LAYER_TYPE_UI;
	ioctl(fd_dev, AICFB_GET_ALPHA_CONFIG, &alpha_bak);
	//set alpha
	alpha.layer_id = AICFB_LAYER_TYPE_UI;
	alpha.enable = 1;
	alpha.mode = 1;
	alpha.value = ctx->alpha_value;
	ioctl(fd_dev, AICFB_UPDATE_ALPHA_CONFIG, &alpha);

	if (ctx->play_thumbnail_time > 0 && strlen(ctx->files.dir_path) > 0)
		player_thumbnail_show(ctx->files.dir_path, 0, 0, ctx->play_thumbnail_time);

	ctx->player = aic_player_create(NULL);
	if (ctx->player == NULL) {
		loge("aic_player_create fail!!!\n");
		goto _EXIT_;
	}
	aic_player_set_event_callback(ctx->player, ctx, event_handle);

	/* create message queue for IPC */
	if (create_msgq(ctx))
		goto _EXIT_;

	play_loop(ctx);

_EXIT_:
	if (ctx) {
		if (ctx->msqid >= 0)
			msgctl(ctx->msqid, IPC_RMID, NULL);
		if (ctx->player) {
			aic_player_destroy(ctx->player);
			ctx->player = NULL;
		}
		if (ctx->capture_info.file_path) {
			mpp_free(ctx->capture_info.file_path);
			ctx->capture_info.file_path = NULL;
		}
		mpp_free(ctx);
		ctx = NULL;
	}
	if (fd_dev > 0) {
		//restore alpha
		ioctl(fd_dev, AICFB_UPDATE_ALPHA_CONFIG, &alpha_bak);
		close(fd_dev);
	}
	return 0;
}
