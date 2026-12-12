/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 */

#ifndef __MPP_DISP_SERVER_H__
#define __MPP_DISP_SERVER_H__

#include <stdint.h>
#include <stdbool.h>
#include <sys/epoll.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#include "mpp_disp_client_mgr.h"
#include "../../util/buffer.h"

/**
 * DOC: overview
 *
 * MPP Display - IPC Server Main Interface
 *
 * Main server loop with epoll event handling.
 * Per-CRTC commit queues for independent multi-display VSYNC processing.
 */

struct mpp_disp_plane_info;
struct mpp_disp_planner;

#define EPOLL_MAX_EVENTS		16
#define MPP_DISP_MAX_PLANES_PER_CRTC	(MPP_DISP_MAX_GROUPS * MPP_DISP_WINDOW_MAX)
#define MPP_DISP_MAX_COMMITS		32
#define MPP_DISP_MAX_MERGED_LAYERS	64
/* Max wait for a late page-flip before it is declared lost */
#define MPP_DISP_FLIP_GRACE_MS		150

/*
 * Per-CRTC layer collection context.
 * Allocated once at init, reused every VSYNC cycle.
 * Only runtime counters (num_layers, nr_active, crtc_id) are reset each frame.
 */
struct mpp_disp_crtc_commit_ctx {
	uint32_t crtc_id;
	int nr_active;
	struct mpp_disp_output out;
	struct mpp_disp_layer *layer_ptrs[MPP_DISP_MAX_MERGED_LAYERS];
};

/* Per-plane FB state tracking */
struct mpp_disp_plane_fb_state {
	uint32_t plane_id;
	uint32_t fb_id;
	uint32_t gem_handle;
	uint32_t client_id;
};

/*
 * Per-CRTC persistent state.
 * Groups VSYNC tracking, commit queue, layer collection context, and the
 * planes this CRTC has lit up.
 */
struct mpp_disp_crtc_state {
	uint32_t crtc_index;
	uint32_t vblank_seq;
	/* Doorbells received, not yet submitted */
	uint32_t pending_client_ids[MPP_DISP_MAX_COMMITS];
	int num_pending;

	/* Submitted with PAGE_FLIP_EVENT, waiting for flip */
	uint32_t inflight_client_ids[MPP_DISP_MAX_COMMITS];
	int num_inflight;
	uint32_t inflight_token;
	uint64_t inflight_submit_us;	/* CLOCK_MONOTONIC when submitted */

	struct mpp_disp_crtc_commit_ctx commit_ctx;
	struct mpp_disp_plane_fb_state plane_fb_state[MPP_DISP_MAX_PLANES_PER_CRTC];
};

struct util_fb_cache_entry;

/* Server context */
struct mpp_disp_server {
	int drm_fd;
	int sock_fd;
	int epoll_fd;

	struct mpp_disp_client_mgr *client_mgr;

	bool running;

	/* DRM resources (queried once at init) */
	drmModeRes *drm_mode_res;
	drmModePlaneRes *drm_plane_res;
	struct mpp_disp_plane_info *plane_info;
	drmModePlane **plane_res;
	int num_planes;

	/* Property ID cache (indexed by plane array index) */
	struct mpp_disp_plane_prop_cache *prop_cache;
	int prop_cache_count;

	/* Planners (one per CRTC, created at init) */
	struct mpp_disp_planner *planners[MPP_DISP_MAX_CRTCS];

	/* Per-CRTC state: VSYNC, commit queue, layer ctx, plane tracking */
	struct mpp_disp_crtc_state crtcs[MPP_DISP_MAX_CRTCS];
	int num_crtcs;
	struct mpp_size crtc_sizes[MPP_DISP_MAX_CRTCS];
};

int mpp_disp_server_init(struct mpp_disp_server *server,
			const char *socket_path,
			const char *drm_node);
void mpp_disp_server_cleanup(struct mpp_disp_server *server,
			    const char *socket_path);
int mpp_disp_server_run(struct mpp_disp_server *server);
void mpp_disp_server_stop(struct mpp_disp_server *server);

int mpp_disp_find_crtc_index(const struct mpp_disp_server *server,
			    uint32_t crtc_id);

const struct mpp_disp_plane_prop_cache *
_get_prop_cache(const struct mpp_disp_server *server, uint32_t plane_id);

#endif /* __MPP_DISP_SERVER_H__ */
