/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * author: <che.jiang@artinchip.com>
 * Desc: thumbnail extractor
 */

#ifndef AIC_THUMBNAIL_H
#define AIC_THUMBNAIL_H

#include "aic_middle_media_common.h"
#include <video/mpp_types.h>

#ifdef __cplusplus
extern "C" {
#endif


#define THUMB_MAX_WIDTH 320
#define THUMB_MAX_HEIGHT 240

struct aic_thumbnail;

struct aic_thumbnail_frame_info {
	int64_t time_us;
	int width;
	int height;
	int format;
	int flag;
};

/**
 * aic_thumbnail_create - create a thumbnail extractor context
 *
 * Return: handle on success, NULL on failure.
 */
struct aic_thumbnail *aic_thumbnail_create(void);

/**
 * aic_thumbnail_set_url - set the media file URL
 * @t:   thumbnail handle
 * @url: file path or URI (e.g. "/data/video.mp4", "file:///data/video.mp4")
 *
 * Opens the stream, creates a parser, and retrieves media info.
 * Must be called before aic_thumbnail_get_frame().
 *
 * Return: 0 on success, negative on error.
 */
int aic_thumbnail_set_url(struct aic_thumbnail *t, const char *url);

/**
 * aic_thumbnail_get_frame - extract a thumbnail frame at the given time
 * @t:       thumbnail handle
 * @info:    thumbnail frame info
 *
 * The frame is owned by the context until returned via
 * aic_thumbnail_put_frame(). Each call releases the previous frame.
 *
 * Return: mpp_frame pointer on success, NULL on failure.
 */
struct mpp_frame *aic_thumbnail_get_frame(struct aic_thumbnail *t,
					  struct aic_thumbnail_frame_info *info);

/**
 * aic_thumbnail_put_frame - release a frame obtained from get_frame()
 * @t:     thumbnail handle
 * @frame: frame pointer returned by aic_thumbnail_get_frame()
 */
int aic_thumbnail_put_frame(struct aic_thumbnail *t,
			     struct mpp_frame *frame);

/**
 * aic_thumbnail_get_media_info - get media information
 * @t:    thumbnail handle
 * @info: output media info structure
 *
 * Return: 0 on success, negative on error.
 */
int aic_thumbnail_get_media_info(struct aic_thumbnail *t,
				 struct aic_av_media_info *info);

/**
 * aic_thumbnail_destroy - release all resources (decoder, parser, GE,
 *                         thumbnail frame and dmabuf)
 * @t: thumbnail handle
 */
void aic_thumbnail_destroy(struct aic_thumbnail *t);

#ifdef __cplusplus
}
#endif

#endif /* AIC_THUMBNAIL_H */
