/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#include "mpp_ge.h"
#include "dma_allocator.h"
#include "mpp_disp_internal.h"
#include "mpp_disp_commit.h"
#include "../planner/mpp_disp_planner.h"

/**
 * DOC: overview
 *
 * MPP Display - Direct Commit Executor
 *
 * Single-output atomic commit via drmModeAtomicReq.
 * Async variant: non-blocking commit with page_flip event notification.
 */

/*
 * _get_prop_cache - Look up cached property IDs for a plane
 */
static const struct mpp_disp_plane_prop_cache *
_get_prop_cache(const struct mpp_disp_device *dev, uint32_t plane_id)
{
	for (int i = 0; i < dev->prop_cache_count; i++) {
		if (dev->prop_cache[i].plane_id == plane_id)
			return &dev->prop_cache[i];
	}
	return NULL;
}

/*
 * _add_rect_plane - Add properties for an active RECT plane to atomic req
 *
 * Uses cached property IDs from device init to avoid per-frame GetProperty ioctls.
 * Writes the complete plane state: callers do object-level diffing, not
 * per-property diffing.
 */
static void _add_rect_plane(struct mpp_disp_device *dev,
			    drmModeAtomicReq *req,
			    struct mpp_disp_output *output,
			    uint32_t plane_id,
			    struct mpp_disp_layer *layer,
			    int rect_zpos)
{
	const struct mpp_disp_plane_prop_cache *pc;
	uint32_t fb_id;

	if (plane_id == 0 || !layer)
		return;

	pc = _get_prop_cache(dev, plane_id);
	if (!pc)
		return;

	fb_id = layer->fb_entry ? layer->fb_entry->fb_id : layer->fb_id;

	DISP_TRACE("Plane %u: crtc_id=%u, fb_id=%u, crtc=[%d,%d,%d,%d], "
		"src=[%u,%u,%u,%u], rect_zpos=%d\n",
		plane_id, output->crtc_id, fb_id,
		layer->pending.crtc_x, layer->pending.crtc_y,
		layer->pending.crtc_w, layer->pending.crtc_h,
		layer->pending.src_x, layer->pending.src_y,
		layer->pending.src_w, layer->pending.src_h,
		rect_zpos);

	drmModeAtomicAddProperty(req, plane_id, pc->crtc_id, output->crtc_id);
	if (fb_id)
		drmModeAtomicAddProperty(req, plane_id, pc->fb_id, fb_id);
	drmModeAtomicAddProperty(req, plane_id, pc->crtc_x, layer->pending.crtc_x);
	drmModeAtomicAddProperty(req, plane_id, pc->crtc_y, layer->pending.crtc_y);
	drmModeAtomicAddProperty(req, plane_id, pc->crtc_w, layer->pending.crtc_w);
	drmModeAtomicAddProperty(req, plane_id, pc->crtc_h, layer->pending.crtc_h);
	drmModeAtomicAddProperty(req, plane_id, pc->src_x, layer->pending.src_x);
	drmModeAtomicAddProperty(req, plane_id, pc->src_y, layer->pending.src_y);
	drmModeAtomicAddProperty(req, plane_id, pc->src_w, layer->pending.src_w);
	drmModeAtomicAddProperty(req, plane_id, pc->src_h, layer->pending.src_h);

	/*
	 * Rect order uses the ArtInChip custom rect_zpos property, not the
	 * standard zpos.  layer_zpos is deliberately left untouched so the
	 * driver keeps its DT-derived layer order (primary at slot 0).
	 */
	if (pc->rect_zpos)
		drmModeAtomicAddProperty(req, plane_id, pc->rect_zpos,
					 rect_zpos);

	/* alpha_en is layer-level and must be written even when disabled. */
	if (pc->alpha_en)
		drmModeAtomicAddProperty(req, plane_id, pc->alpha_en,
					 layer->pending.alpha_enable ? 1 : 0);
	if (pc->alpha_mode)
		drmModeAtomicAddProperty(req, plane_id, pc->alpha_mode,
					 layer->pending.alpha_mode);
	if (pc->global_alpha)
		drmModeAtomicAddProperty(req, plane_id, pc->global_alpha,
					 layer->pending.alpha_value);
	if (pc->blend_mode)
		drmModeAtomicAddProperty(req, plane_id, pc->blend_mode,
					 layer->pending.blend_mode);
}

/*
 * _add_rect_disable - Disable a previously active RECT plane
 *
 * A plane is fully detached only when both CRTC_ID and FB_ID are zero.
 */
static void _add_rect_disable(struct mpp_disp_device *dev,
			      drmModeAtomicReq *req, uint32_t plane_id)
{
	const struct mpp_disp_plane_prop_cache *pc;

	if (plane_id == 0)
		return;

	pc = _get_prop_cache(dev, plane_id);
	if (!pc)
		return;

	drmModeAtomicAddProperty(req, plane_id, pc->crtc_id, 0);
	drmModeAtomicAddProperty(req, plane_id, pc->fb_id, 0);
}

/*
 * The driver writes LAYER_PRE_MUL_EN only when a group goes from all-off
 * to active.  If a group stays active while its blend category changes,
 * re-light it with a blocking disable pass before the main commit.
 */
static int _relight_changed_groups(struct mpp_disp_device *dev,
				   const struct mpp_disp_group_config *cfg,
				   const struct mpp_disp_group_config *prev)
{
	drmModeAtomicReq *req;
	bool needed = false;
	int ret;

	for (int i = 0; i < MPP_DISP_MAX_GROUPS; i++) {
		if (!cfg[i].active || !prev[i].active)
			continue;
		if (cfg[i].alpha_blend != prev[i].alpha_blend) {
			needed = true;
			break;
		}
	}

	if (!needed)
		return 0;

	req = drmModeAtomicAlloc();
	if (!req)
		return -ENOMEM;

	for (int i = 0; i < MPP_DISP_MAX_GROUPS; i++) {
		if (!cfg[i].active || !prev[i].active)
			continue;
		if (cfg[i].alpha_blend == prev[i].alpha_blend)
			continue;

		for (int w = 0; w < prev[i].nr_windows; w++)
			_add_rect_disable(dev, req, prev[i].plane_ids[w]);
	}

	ret = drmModeAtomicCommit(dev->drm_fd, req, 0, NULL);
	drmModeAtomicFree(req);

	if (ret < 0)
		DISP_ERR("Re-light disable commit failed: %s\n",
			 strerror(errno));

	return ret;
}

static bool _plane_in_current(const uint32_t *planes, int nr_planes,
			      uint32_t plane_id)
{
	for (int i = 0; i < nr_planes; i++) {
		if (planes[i] == plane_id)
			return true;
	}
	return false;
}

/*
 * _add_output_planes_to_req - Build the complete object-level delta
 *
 * Every plane in the current plan is written in full.  Planes that were
 * in the previous plan but are absent now are disabled.  This is a plane
 * set difference, not a per-property diff.
 *
 * The caller collects contributions from all outputs into the same req,
 * then calls drmModeAtomicCommit once.
 */
static void _add_output_planes_to_req(struct mpp_disp_device *dev,
				       struct mpp_disp_output *output,
				       const struct mpp_disp_group_config *cfg,
				       const struct mpp_disp_group_config *prev,
				       drmModeAtomicReq *req)
{
	uint32_t current[MPP_DISP_MAX_LAYERS];
	int nr_current = 0;

	/* Current plan: full write for every active plane. */
	for (int i = 0; i < MPP_DISP_MAX_GROUPS; i++) {
		if (!cfg[i].active)
			continue;

		for (int w = 0; w < cfg[i].nr_windows; w++) {
			int idx = cfg[i].window_indices[w];
			uint32_t plane_id = cfg[i].plane_ids[w];
			struct mpp_disp_layer *layer;

			if (idx < 0 || idx >= output->num_layers || !plane_id)
				continue;

			layer = output->layers[idx];
			if (!layer)
				continue;

			if (nr_current < (int)ARRAY_SIZE(current))
				current[nr_current++] = plane_id;

			_add_rect_plane(dev, req, output, plane_id, layer,
					cfg[i].rect_zpos[w]);
		}
	}

	/* Previous plan minus current plan: disable departed planes. */
	for (int i = 0; i < MPP_DISP_MAX_GROUPS; i++) {
		if (!prev[i].active)
			continue;

		for (int w = 0; w < prev[i].nr_windows; w++) {
			uint32_t plane_id = prev[i].plane_ids[w];

			if (!plane_id)
				continue;
			if (_plane_in_current(current, nr_current, plane_id))
				continue;

			_add_rect_disable(dev, req, plane_id);
		}
	}
}

/**
 * mpp_disp_direct_commit - Atomic commit for a single output
 * @output: Output to commit
 * @flags:  DRM atomic commit flags
 *
 * Uses the output's planner to allocate layers to hardware planes,
 * then builds a drmModeAtomicReq and commits it.
 *
 * On DRM failure, the planner baseline is not advanced, preserving
 * the last successfully displayed state for the next frame.
 *
 * Return: 0 on success, negative errno on failure.
 */
static int mpp_disp_direct_commit(struct mpp_disp_output *output, uint32_t flags)
{
	struct mpp_disp_device *dev = output->device;
	drmModeAtomicReq *req;
	int ret;

	if (!output->planner)
		return -EINVAL;

	ret = mpp_disp_planner_allocate(output->planner, output);
	if (ret < 0) {
		DISP_ERR("Planner allocation failed: %d\n", ret);
		return ret;
	}

	/* Build atomic request */
	req = drmModeAtomicAlloc();
	if (!req)
		return -ENOMEM;

	const struct mpp_disp_group_config *cfg =
		mpp_disp_planner_get_configs(output->planner);
	const struct mpp_disp_group_config *prev =
		mpp_disp_planner_get_prev_configs(output->planner);

	if (!(flags & DRM_MODE_ATOMIC_TEST_ONLY)) {
		ret = _relight_changed_groups(dev, cfg, prev);
		if (ret < 0) {
			drmModeAtomicFree(req);
			return ret;
		}
	}

	_add_output_planes_to_req(dev, output, cfg, prev, req);

	struct timespec t0, t1;
	clock_gettime(CLOCK_MONOTONIC, &t0);
	ret = drmModeAtomicCommit(dev->drm_fd, req, flags, NULL);
	clock_gettime(CLOCK_MONOTONIC, &t1);

	if (ret < 0) {
		DISP_ERR("Atomic commit failed: %s\n", strerror(-ret));
	} else {
		long elapsed_us = (t1.tv_sec - t0.tv_sec) * 1000000L +
				  (t1.tv_nsec - t0.tv_nsec) / 1000L;
		DISP_DBG("Atomic commit: %ld us\n", elapsed_us);
	}

	drmModeAtomicFree(req);

	/* Advance baselines only on a real, successful commit. */
	if (ret >= 0 && !(flags & DRM_MODE_ATOMIC_TEST_ONLY)) {
		mpp_disp_planner_commit(output->planner);
		mpp_disp_output_swap_state(output);
	}

	return ret;
}

/*
 * _direct_executor_execute_async - Direct mode asynchronous commit
 * @output:       Output to commit
 * @flags:        DRM atomic commit flags
 * @out_event_fd: [out] eventfd for completion notification
 *
 * Performs planner allocation, builds an atomic request, and issues a
 * non-blocking drmModeAtomicCommit() with PAGE_FLIP_EVENT.
 * Returns immediately with an event_fd that signals on page flip.
 *
 * On failure, all resources (req, event_fd) are cleaned up before return.
 *
 * Return: 0 on success, negative errno on failure.
 */
static int _direct_executor_execute_async(struct mpp_disp_output *output,
					  uint32_t flags, int *out_event_fd)
{
	struct mpp_disp_device *dev = output->device;
	struct mpp_disp_direct_ctx *ctx;
	drmModeAtomicReq *req;
	const struct mpp_disp_group_config *cfg;
	const struct mpp_disp_group_config *prev;
	uint32_t async_flags;
	int event_fd = -1;
	int ci;
	int ret;

	if (flags & ~DRM_MODE_ATOMIC_ALLOW_MODESET) {
		DISP_ERR("Invalid flags 0x%x for direct async commit, supported: 0x%x\n",
			flags, DRM_MODE_ATOMIC_ALLOW_MODESET);
		return -EINVAL;
	}

	if (output->crtc_index < 0 ||
	    output->crtc_index >= MPP_DISP_MAX_CRTCS) {
		DISP_ERR("Invalid CRTC index %d\n", output->crtc_index);
		return -EINVAL;
	}
	ci = output->crtc_index;

	if (out_event_fd) {
		event_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
		if (event_fd < 0) {
			DISP_ERR("Failed to create async eventfd: %s\n",
				 strerror(errno));
			return -errno;
		}

		/* Register before the commit so the flip handler can signal it */
		pthread_mutex_lock(&dev->async.lock);
		dev->async.slots[ci].event_fd = event_fd;
		pthread_mutex_unlock(&dev->async.lock);
	}

	if (!output->planner) {
		ret = -EINVAL;
		goto err_fd;
	}

	ret = mpp_disp_planner_allocate(output->planner, output);
	if (ret < 0) {
		DISP_ERR("Planner allocation failed: %d\n", ret);
		goto err_fd;
	}

	/* Build atomic request */
	req = drmModeAtomicAlloc();
	if (!req) {
		ret = -ENOMEM;
		goto err_fd;
	}

	cfg = mpp_disp_planner_get_configs(output->planner);
	prev = mpp_disp_planner_get_prev_configs(output->planner);

	ret = _relight_changed_groups(dev, cfg, prev);
	if (ret < 0)
		goto err_req;

	_add_output_planes_to_req(dev, output, cfg, prev, req);

	/* Per-commit context identifies this output on page flip */
	ctx = calloc(1, sizeof(*ctx));
	if (!ctx) {
		ret = -ENOMEM;
		goto err_req;
	}
	ctx->dev = dev;
	ctx->slot = &dev->async.slots[ci];
	ctx->req = req;
	ctx->slot->direct = ctx;

	/* Non-blocking atomic commit with PAGE_FLIP_EVENT */
	async_flags = flags | DRM_MODE_ATOMIC_NONBLOCK |
		      DRM_MODE_PAGE_FLIP_EVENT;

	ret = drmModeAtomicCommit(dev->drm_fd, req, async_flags, ctx);
	if (ret < 0) {
		DISP_ERR("Async atomic commit failed: %s\n", strerror(errno));
		ret = -errno;
		ctx->slot->direct = NULL;
		free(ctx);
		goto err_req;
	}

	if (out_event_fd) {
		*out_event_fd = event_fd;
		DISP_DBG("Async commit queued: eventfd=%d\n", event_fd);
	}
	return 0;

err_req:
	drmModeAtomicFree(req);
err_fd:
	if (event_fd >= 0) {
		pthread_mutex_lock(&dev->async.lock);
		if (dev->async.slots[ci].event_fd == event_fd)
			dev->async.slots[ci].event_fd = -1;
		pthread_mutex_unlock(&dev->async.lock);
		close(event_fd);
	}
	return ret;
}

/*
 * Direct Commit Executor vtable
 */
static int _direct_executor_init(struct mpp_disp_device *dev, const char *config)
{
	(void)dev;
	(void)config;
	return 0;
}

static int _direct_executor_execute(struct mpp_disp_output *output,
				    uint32_t flags)
{
	if (flags & ~(DRM_MODE_ATOMIC_TEST_ONLY | DRM_MODE_ATOMIC_ALLOW_MODESET)) {
		DISP_ERR("Invalid flags 0x%x for direct sync commit, supported: 0x%x\n",
			flags, DRM_MODE_ATOMIC_TEST_ONLY | DRM_MODE_ATOMIC_ALLOW_MODESET);
		return -EINVAL;
	}
	return mpp_disp_direct_commit(output, flags);
}

static void _direct_executor_destroy(struct mpp_disp_device *dev)
{
	(void)dev;
}

const struct commit_executor direct_executor = {
	.init          = _direct_executor_init,
	.execute       = _direct_executor_execute,
	.execute_async = _direct_executor_execute_async,
	.destroy       = _direct_executor_destroy,
};
