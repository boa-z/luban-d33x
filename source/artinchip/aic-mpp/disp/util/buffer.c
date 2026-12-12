/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 */

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#include "mpp_disp_internal.h"
#include "util/format.h"
#include "util/buffer.h"

static struct util_fb_cache_entry *
_lookup_by_fd(int drm_fd, struct mpp_list *head, struct mpp_buf *buf)
{
	struct util_fb_cache_entry *entry;
	struct util_fb_cache_entry *tmp;
	const struct util_format_info *finfo;
	int num_planes;

	finfo = util_format_lookup_mpp(buf->format);
	num_planes = finfo ? finfo->planes : 1;

	mpp_list_for_each_entry_safe(entry, tmp, head, node) {
		if (memcmp(entry->buf.fd, buf->fd, num_planes * sizeof(int)) != 0)
			continue;
		if (entry->buf.size.width  == buf->size.width  &&
		    entry->buf.size.height == buf->size.height &&
		    entry->buf.format      == buf->format)
			return entry;
		DISP_WARN("FB cache evicted: fd=%d, old=%ux%u fmt=0x%x, new=%ux%u fmt=0x%x\n",
		       buf->fd[0], entry->buf.size.width, entry->buf.size.height,
		       entry->buf.format, buf->size.width, buf->size.height,
		       buf->format);
		util_fb_cache_remove(drm_fd, head, entry);
		return NULL;
	}
	return NULL;
}

/*
 * _lookup_by_ino - Find cache entry by dma-buf inode and buffer geometry
 * @head:   Per-client cache list head
 * @ino:    dma-buf inode from fstat(fd[0])
 * @width:  Buffer width in pixels
 * @height: Buffer height in pixels
 * @format: DRM fourcc pixel format
 *
 * Compound key (ino, width, height, format) uniquely identifies a dma-buf
 * across repeated SCM_RIGHTS transfers, where each transfer yields a new
 * fd number and any subsequent drmPrimeFDToHandle would produce a new GEM
 * handle.  The inode is stable for the lifetime of the dma-buf.
 *
 * Return: matching entry, NULL if not cached.
 */
static struct util_fb_cache_entry *
_lookup_by_ino(struct mpp_list *head, ino_t ino,
	       uint32_t width, uint32_t height, uint32_t format)
{
	struct util_fb_cache_entry *entry;

	mpp_list_for_each_entry(entry, head, node) {
		if (entry->dma_ino == ino   &&
		    entry->width   == width &&
		    entry->height  == height &&
		    entry->format  == format)
			return entry;
	}
	return NULL;
}

static int _import_and_create_fb(int drm_fd, struct mpp_buf *buf,
				  const struct util_format_info *finfo,
				  uint32_t *handles, uint32_t *fb_id)
{
	uint32_t pitches[4] = {0};
	uint32_t offsets[4] = {0};
	int num_planes = finfo->planes;
	int i, ret;

	for (i = 0; i < num_planes; i++) {
		ret = drmPrimeFDToHandle(drm_fd, buf->fd[i], &handles[i]);
		if (ret < 0)
			return ret;
		pitches[i] = buf->stride[i];
	}

	ret = drmModeAddFB2(drm_fd, buf->size.width, buf->size.height,
			    finfo->drm_fourcc, handles, pitches, offsets,
			    fb_id, 0);
	if (ret < 0)
		return -errno;

	return 0;
}

static void _close_handles(int drm_fd, int count, uint32_t *handles)
{
	int i;

	for (i = 0; i < count; i++) {
		if (handles[i])
			drmCloseBufferHandle(drm_fd, handles[i]);
	}
}

static struct util_fb_cache_entry *
_entry_alloc(struct mpp_buf *buf, uint32_t fb_id, int num_planes,
	      uint32_t *handles, struct mpp_list *head)
{
	struct util_fb_cache_entry *entry;

	entry = calloc(1, sizeof(*entry));
	if (!entry)
		return NULL;

	memcpy(&entry->buf, buf, sizeof(*buf));
	entry->fb_id      = fb_id;
	entry->gem_handle = handles[0];
	entry->num_planes = num_planes;
	memcpy(entry->gem_handles, handles, num_planes * sizeof(uint32_t));

	mpp_list_add_head(&entry->node, head);

	DISP_DBG("FB cache new: fb_id=%u, fd=%d, fmt=0x%x, %ux%u\n",
	       entry->fb_id, buf->fd[0], buf->format,
	       buf->size.width, buf->size.height);
	return entry;
}

/**
 * util_fb_cache_acquire - Acquire framebuffer entry by DMA-BUF fd (DIRECT path)
 * @drm_fd: DRM file descriptor
 * @head:   List head
 * @buf:    Buffer descriptor with fd[] populated
 *
 * Looks up by fd[0]. On hit, validates size/format to guard against fd reuse.
 * On miss, imports all planes and creates a DRM framebuffer.
 * Entries are only evicted on fd conflict with mismatched geometry/format;
 * otherwise they persist for the lifetime of the cache.
 *
 * Return: entry pointer, NULL on failure.
 */
struct util_fb_cache_entry *
util_fb_cache_acquire(int drm_fd, struct mpp_list *head, struct mpp_buf *buf)
{
	const struct util_format_info *finfo;
	struct util_fb_cache_entry *entry;
	uint32_t handles[4] = {0};
	uint32_t fb_id;
	int num_planes;
	int ret;

	entry = _lookup_by_fd(drm_fd, head, buf);
	if (entry)
		return entry;

	finfo = util_format_lookup_mpp(buf->format);
	if (!finfo)
		return NULL;
	num_planes = finfo->planes;

	ret = _import_and_create_fb(drm_fd, buf, finfo, handles, &fb_id);
	if (ret < 0)
		goto out_handles;

	entry = _entry_alloc(buf, fb_id, num_planes, handles, head);
	if (!entry) {
		drmModeRmFB(drm_fd, fb_id);
		goto out_handles;
	}

	return entry;

out_handles:
	DISP_ERR("Failed to acquire fb cache\n");
	_close_handles(drm_fd, num_planes, handles);
	return NULL;
}

/**
 * util_fb_cache_import - Acquire framebuffer entry by dma-buf inode (IPC server)
 * @drm_fd:     DRM file descriptor
 * @head:       Per-client cache list head
 * @dma_fds:    DMA-BUF fds from client via SCM_RIGHTS
 * @num_planes: Number of planes
 * @width:      Buffer width in pixels
 * @height:     Buffer height in pixels
 * @format:     DRM fourcc pixel format
 * @strides:    Per-plane stride in bytes
 * @out_entry:  Returns cache entry pointer
 *
 * Uses fstat(fd[0]) to obtain the dma-buf inode, then looks up by compound
 * key (ino, width, height, format).  On hit the cached GEM handles and FB
 * are reused — no new DRM resources are allocated.  On miss the planes are
 * imported via drmPrimeFDToHandle and a DRM framebuffer is created.
 *
 * The caller owns the received fds and must close them after this call.
 *
 * Return: fb_id (>0), 0 if no buffer, negative errno on failure.
 */
int util_fb_cache_import(int drm_fd, struct mpp_list *head,
			 int *dma_fds, int num_planes,
			 int width, int height, uint32_t format,
			 uint32_t *strides,
			 struct util_fb_cache_entry **out_entry)
{
	struct util_fb_cache_entry *entry;
	uint32_t handles[4], pitches[4], offsets[4];
	uint32_t gem_handles[4] = {0};
	uint32_t fb_id;
	struct stat st;
	ino_t ino = 0;
	int i, ret;

	*out_entry = NULL;

	if (!dma_fds || dma_fds[0] < 0 || num_planes <= 0)
		return 0;

	/* Obtain dma-buf identity via inode; stable across SCM_RIGHTS */
	if (fstat(dma_fds[0], &st) == 0)
		ino = st.st_ino;

	/* Cache hit: reuse existing GEM handles and FB */
	if (ino != 0) {
		entry = _lookup_by_ino(head, ino, (uint32_t)width,
				       (uint32_t)height, format);
		if (entry) {
			*out_entry = entry;
			return entry->fb_id;
		}
	}

	/* Cache miss: import all planes and create DRM framebuffer */
	for (i = 0; i < num_planes; i++) {
		ret = drmPrimeFDToHandle(drm_fd, dma_fds[i], &gem_handles[i]);
		if (ret < 0)
			goto out_handles;
		pitches[i] = strides[i];
		offsets[i] = 0;
		handles[i] = gem_handles[i];
	}

	ret = drmModeAddFB2(drm_fd, width, height, format,
			    handles, pitches, offsets, &fb_id, 0);
	if (ret < 0) {
		ret = -errno;
		goto out_handles;
	}

	entry = calloc(1, sizeof(*entry));
	if (!entry) {
		drmModeRmFB(drm_fd, fb_id);
		ret = -ENOMEM;
		goto out_handles;
	}

	entry->dma_ino    = ino;
	entry->width      = (uint32_t)width;
	entry->height     = (uint32_t)height;
	entry->format     = format;
	entry->fb_id      = fb_id;
	entry->gem_handle = gem_handles[0];
	entry->num_planes = num_planes;
	memcpy(entry->gem_handles, gem_handles,
	       num_planes * sizeof(uint32_t));

	mpp_list_add_head(&entry->node, head);

	DISP_DBG("FB cache new: fb_id=%u, ino=%lu, fmt=0x%x, %ux%u\n",
		fb_id, (unsigned long)ino, format, width, height);
	*out_entry = entry;
	return fb_id;

out_handles:
	for (i = 0; i < num_planes; i++) {
		if (gem_handles[i])
			drmCloseBufferHandle(drm_fd, gem_handles[i]);
	}
	return ret;
}

/**
 * util_fb_cache_remove - Unlink entry and release DRM resources
 * @drm_fd: DRM fd, -1 to skip DRM cleanup (fd-reuse path)
 * @head:   List head
 * @entry:  Entry to remove
 *
 * mpp_list_del() is O(1) via the doubly-linked node.
 * Optionally called by the server on client disconnect to clean up
 * zombie entries.
 */
void util_fb_cache_remove(int drm_fd, struct mpp_list *head,
			  struct util_fb_cache_entry *entry)
{
	int i;

	DISP_DBG("FB cache remove: fb_id=%u, fd=%d\n",
	       entry->fb_id, entry->buf.fd[0]);

	mpp_list_del(&entry->node);

	if (drm_fd >= 0 && entry->fb_id)
		drmModeRmFB(drm_fd, entry->fb_id);

	for (i = 0; i < entry->num_planes; i++) {
		if (drm_fd >= 0 && entry->gem_handles[i])
			drmCloseBufferHandle(drm_fd, entry->gem_handles[i]);
	}

	free(entry);
}

/**
 * util_fb_cache_destroy - Free all entries and their DRM resources
 * @drm_fd: DRM file descriptor
 * @head:   List head
 *
 * The only bulk cleanup point. Uses mpp_list_for_each_entry_safe for
 * safe removal during traversal.
 */
void util_fb_cache_destroy(int drm_fd, struct mpp_list *head)
{
	struct util_fb_cache_entry *entry, *tmp;
	int i, count = 0;

	mpp_list_for_each_entry_safe(entry, tmp, head, node) {
		mpp_list_del(&entry->node);

		if (entry->fb_id)
			drmModeRmFB(drm_fd, entry->fb_id);

		for (i = 0; i < entry->num_planes; i++) {
			if (entry->gem_handles[i])
				drmCloseBufferHandle(drm_fd, entry->gem_handles[i]);
		}

		free(entry);
		count++;
	}

	DISP_INFO("FB cache destroyed: %d entries released\n", count);
}

int util_fb_cache_release(int drm_fd, struct mpp_list *head,
			  struct mpp_buf *buf)
{
	struct util_fb_cache_entry *entry;

	entry = _lookup_by_fd(drm_fd, head, buf);
	if (!entry)
		return -ENOENT;

	util_fb_cache_remove(drm_fd, head, entry);
	return 0;
}

int util_fb_cache_remove_by_ino(int drm_fd, struct mpp_list *head,
				ino_t ino, uint32_t width, uint32_t height,
				uint32_t format)
{
	struct util_fb_cache_entry *entry;

	entry = _lookup_by_ino(head, ino, width, height, format);
	if (!entry)
		return -ENOENT;

	util_fb_cache_remove(drm_fd, head, entry);
	return 0;
}
