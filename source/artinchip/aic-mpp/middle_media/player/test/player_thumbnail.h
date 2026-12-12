/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * author: <che.jiang@artinchip.com>
 * Desc: thumbnail gallery — extract + compose + display on fbdev
 */

#ifndef PLAYER_THUMBNAIL_H
#define PLAYER_THUMBNAIL_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * player_thumbnail_show - scan a directory for video files, extract
 *     a thumbnail for each, compose into a grid via GE, and display
 *     on the fbdev UI layer.
 * @dir_path: directory containing video files
 * @fb_fd:    open framebuffer device fd
 * @thumb_w:  thumbnail width (0 = default 320)
 * @thumb_h:  thumbnail height (0 = default 240)
 * @time_s:   display time
 *
 * Return: number of thumbnails displayed on success, negative on error.
 */
int player_thumbnail_show(const char *dir_path,
			  int thumb_w, int thumb_h, int time_s);

#ifdef __cplusplus
}
#endif

#endif /* PLAYER_THUMBNAIL_H */
