/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 */

#ifndef _UTIL_BUFFER_H_
#define _UTIL_BUFFER_H_

#include <stdint.h>
#include <sys/types.h>
#include "mpp_list.h"
#include <video/mpp_types.h>

#define UTIL_FB_CACHE_MAX_PLANES  4

/**
 * struct util_fb_cache_entry - Per-client framebuffer cache entry
 * @node:        Embedded list node in per-client fb_cache
 * @dma_ino:     dma-buf inode from fstat(fd[0]), compound cache key
 * @width:       Buffer width in pixels, compound cache key
 * @height:      Buffer height in pixels, compound cache key
 * @format:      DRM fourcc pixel format, compound cache key
 * @fb_id:       drmModeAddFB2 result
 * @gem_handle:  Primary plane GEM handle (plane 0)
 * @num_planes:  Number of planes (1=RGB, 2=NV12, 3=YUV420P)
 * @gem_handles: GEM handles for all planes
 *
 * The compound key (dma_ino, width, height, format) uniquely identifies
 * a dma-buf across repeated SCM_RIGHTS transfers.  On cache hit the
 * existing GEM handles and FB are reused without re-import.
 *
 * Lifetime is per-client: entries are freed on disconnect.
 */
struct util_fb_cache_entry {
	struct mpp_list node;
	struct mpp_buf  buf;
	ino_t    dma_ino;
	uint32_t width;
	uint32_t height;
	uint32_t format;
	uint32_t fb_id;
	uint32_t gem_handle;
	int      num_planes;
	uint32_t gem_handles[UTIL_FB_CACHE_MAX_PLANES];
};

struct util_fb_cache_entry *
util_fb_cache_acquire(int drm_fd, struct mpp_list *head, struct mpp_buf *buf);

int util_fb_cache_import(int drm_fd, struct mpp_list *head,
			 int *dma_fds, int num_planes,
			 int width, int height, uint32_t format,
			 uint32_t *strides,
			 struct util_fb_cache_entry **out_entry);


void util_fb_cache_remove(int drm_fd, struct mpp_list *head,
			  struct util_fb_cache_entry *entry);

void util_fb_cache_destroy(int drm_fd, struct mpp_list *head);

int util_fb_cache_release(int drm_fd, struct mpp_list *head,
			  struct mpp_buf *buf);

int util_fb_cache_remove_by_ino(int drm_fd, struct mpp_list *head,
				ino_t ino, uint32_t width, uint32_t height,
				uint32_t format);

#endif /* _UTIL_BUFFER_H_ */
