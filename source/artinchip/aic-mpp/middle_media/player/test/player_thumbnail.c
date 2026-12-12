/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * author: <che.jiang@artinchip.com>
 * Desc: thumbnail gallery — scan dir, extract thumbs, GE compose, render
 * display
 */

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <video/artinchip_fb.h>
#define LOG_DEBUG
#include "aic_render.h"
#include "aic_thumbnail.h"
#include "aic_video_process.h"
#include "dma_allocator.h"
#include "mpp_log.h"
#include "mpp_mem.h"
#include "player_thumbnail.h"

#define MAX_FILES 32
#define PATH_MAX_LEN 1024
#define SUFFIX_NUM 11

static const char *file_suffix[SUFFIX_NUM] = {".h264", ".264", ".mp4", ".avi",
					      ".mkv",  ".ts",  ".flv", ".mpg",
					      ".mpeg", ".mov", ".m3u8"};


static int scan_video_files(const char *dir, char paths[][PATH_MAX_LEN],
			    int max_files)
{
	DIR *d = opendir(dir);
	struct dirent *ent;
	char *ext;
	int i, n = 0;

	if (!d) {
		loge("opendir %s failed", dir);
		return -1;
	}
	while ((ent = readdir(d)) && n < max_files) {
		if (ent->d_name[0] == '.')
			continue;
		ext = strrchr(ent->d_name, '.');
		if (!ext)
			continue;
		for (i = 0; i < SUFFIX_NUM; i++)
			if (!strncasecmp(ext, file_suffix[i], strlen(file_suffix[i])))
				break;
		if (i == SUFFIX_NUM)
			continue;
		snprintf(paths[n], PATH_MAX_LEN, "%s/%s", dir, ent->d_name);
		n++;
	}
	closedir(d);
	return n;
}

static struct aic_thumbnail *extract_one(const char *path,
					 struct mpp_frame **pframe,
					 int thumb_w, int thumb_h)
{
	struct aic_thumbnail *t;
	struct aic_thumbnail_frame_info info;

	t = aic_thumbnail_create();
	if (!t) {
		loge("aic_thumbnail_create failed");
		return NULL;
	}

	if (aic_thumbnail_set_url(t, path)) {
		loge("skip %s", path);
		goto err;
	}

	memset(&info, 0, sizeof(info));
	info.time_us = 0;
	info.width = thumb_w;
	info.height = thumb_h;
	info.format = MPP_FMT_NV12;

	*pframe = aic_thumbnail_get_frame(t, &info);
	if (!*pframe) {
		loge("no frame: %s", path);
		goto err;
	}

	return t;

err:
	aic_thumbnail_destroy(t);
	return NULL;
}

static int compose_and_render(struct aic_video_process *vp,
			      struct aic_video_render *render,
			      struct mpp_frame **frames, int count, int cols,
			      int rows, int screen_w, int screen_h, int time_s)
{
	unsigned int stride[3], phy[3];
	struct mpp_frame canvas_frame;
	struct mpp_rect disp_rect;
	int dma_fd = -1;
	int idx, col, row, x, y;
	int cell_w, cell_h;
	int ret = -1;

	cell_w = (screen_w / cols) & ~1;
	cell_h = (screen_h / rows) & ~1;

	memset(&canvas_frame, 0, sizeof(canvas_frame));
	dma_fd = dmabuf_device_open();
	if (dma_fd < 0) {
		loge("dmabuf_device_open");
		return -1;
	}
	if (dmabuf_alloc_planar(dma_fd, screen_w, screen_h, MPP_FMT_NV12,
				stride, &canvas_frame.buf.fd[0], phy)) {
		loge("dmabuf_alloc_planar");
		goto out;
	}
	canvas_frame.buf.buf_type = MPP_DMA_BUF_FD;
	canvas_frame.buf.format = MPP_FMT_NV12;
	canvas_frame.buf.stride[0] = stride[0];
	canvas_frame.buf.stride[1] = stride[1];
	logd("canvas: fd[0]=%d fd[1]=%d fmt=%d %dx%d, stride:%d %d",
	     canvas_frame.buf.fd[0], canvas_frame.buf.fd[1],
	     canvas_frame.buf.format, screen_w, screen_h, stride[0], stride[1]);
	canvas_frame.buf.size.width = screen_w;
	canvas_frame.buf.size.height = screen_h;
	canvas_frame.buf.crop_en = 1;

	for (idx = 0; idx < count; idx++) {
		col = idx % cols;
		row = idx / cols;
		x = col * cell_w;
		y = row * cell_h;

		canvas_frame.buf.crop.x = x;
		canvas_frame.buf.crop.y = y;
		canvas_frame.buf.crop.width = frames[idx]->buf.size.width & ~1;
		canvas_frame.buf.crop.height = frames[idx]->buf.size.height & ~1;

		ret = aic_vp_process(vp, frames[idx], &canvas_frame,
				     MPP_ROTATION_0);
		if (ret)
			loge("vp_process thumb %d failed: %d", idx, ret);
		else
			logd("thumb %d: %dx%d at (%d,%d)", idx,
			     frames[idx]->buf.size.width,
			     frames[idx]->buf.size.height, x, y);
	}

	canvas_frame.buf.crop_en = 0;
	canvas_frame.buf.crop.x = disp_rect.x = 0;
	canvas_frame.buf.crop.y = disp_rect.y = 0;
	canvas_frame.buf.crop.width = disp_rect.width = screen_w;
	canvas_frame.buf.crop.height = disp_rect.height = screen_h;
	aic_video_render_set_on_off(render, 1);
	aic_video_render_set_dis_rect(render, &disp_rect);
	aic_video_render_rend(render, &canvas_frame);
	sleep(time_s);
	ret = count;

out:
	if (canvas_frame.buf.fd[0] > 0)
		dmabuf_free(canvas_frame.buf.fd[0]);
	if (canvas_frame.buf.fd[1] > 0)
		dmabuf_free(canvas_frame.buf.fd[1]);
	if (dma_fd >= 0)
		dmabuf_device_close(dma_fd);
	return ret;
}

int player_thumbnail_show(const char *dir_path, int thumb_w,
			  int thumb_h, int time_s)
{
	struct aic_video_render *render = NULL;
	struct aic_video_process *vp = NULL;
	struct aic_thumbnail **thumbs = NULL;
	struct mpp_frame **frames = NULL;
	char(*paths)[PATH_MAX_LEN] = NULL;
	int file_count, thumb_count = 0;
	int i, ret, display_files;
	struct mpp_size sz;
	int cols, rows;

	if (!dir_path)
		return -1;

	paths = (char(*)[PATH_MAX_LEN])mpp_alloc(MAX_FILES * PATH_MAX_LEN);
	frames = (struct mpp_frame **)mpp_alloc(MAX_FILES * sizeof(*frames));
	thumbs = (struct aic_thumbnail **)mpp_alloc(MAX_FILES *
						    sizeof(*thumbs));
	if (!paths || !frames || !thumbs) {
		loge("mpp_alloc failed");
		ret = -1;
		goto out;
	}
	memset(paths, 0, MAX_FILES * PATH_MAX_LEN);
	memset(frames, 0, MAX_FILES * sizeof(*frames));
	memset(thumbs, 0, MAX_FILES * sizeof(*thumbs));

	if (aic_video_render_create(&render) || !render) {
		loge("aic_video_render_create failed");
		ret = -1;
		goto out;
	}
	aic_video_render_init(render, AICFB_LAYER_TYPE_VIDEO, 0);
	aic_video_render_get_screen_size(render, &sz);

	if (thumb_w <= 0)
		thumb_w = THUMB_MAX_WIDTH;
	if (thumb_h <= 0)
		thumb_h = THUMB_MAX_HEIGHT;
	thumb_w &= ~1;
	thumb_h &= ~1;
	cols = sz.width / THUMB_MAX_WIDTH;
	rows = sz.height / THUMB_MAX_HEIGHT;
	if (cols < 1)
		cols = 1;
	if (rows < 1)
		rows = 1;

	display_files = cols * rows;
	if (display_files > MAX_FILES)
		display_files = MAX_FILES;
	file_count = scan_video_files(dir_path, paths, display_files);
	if (file_count <= 0) {
		loge("no video files");
		ret = -1;
		goto out;
	}

	ret = aic_vp_create(&vp);
	if (ret || !vp) {
		loge("aic_vp_create");
		ret = -1;
		goto out;
	}
	ret = aic_vp_init(vp);
	if (ret) {
		loge("aic_vp_init");
		goto out;
	}

	for (i = 0; i < file_count && thumb_count < display_files; i++) {
		thumbs[thumb_count] = extract_one(paths[i], &frames[thumb_count],
						  thumb_w, thumb_h);
		if (thumbs[thumb_count])
			thumb_count++;
	}
	if (!thumb_count) {
		ret = -1;
		goto out;
	}

	ret = compose_and_render(vp, render, frames, thumb_count, cols, rows,
				 sz.width, sz.height, time_s);

out:
	for (i = 0; i < thumb_count; i++) {
		if (thumbs[i] && frames[i]) {
			aic_thumbnail_put_frame(thumbs[i], frames[i]);
			aic_thumbnail_destroy(thumbs[i]);
		}
	}
	if (vp)
		aic_vp_destroy(vp);
	if (render)
		aic_video_render_destroy(render);
	if (paths)
		mpp_free(paths);
	if (frames)
		mpp_free(frames);
	if (thumbs)
		mpp_free(thumbs);
	return ret;
}
