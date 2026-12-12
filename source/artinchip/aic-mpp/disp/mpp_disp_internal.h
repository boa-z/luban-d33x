/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 */

#ifndef _MPP_DISP_INTERNAL_H_
#define _MPP_DISP_INTERNAL_H_

#include <stddef.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#include <pthread.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <video/mpp_types.h>

#include "mpp_disp.h"
#include "mpp_disp_layer.h"
#include "util/print.h"
#include "commit/mpp_disp_commit.h"
#include "commit/mpp_disp_async.h"

#define ARRAY_SIZE(arr) (sizeof(arr) / sizeof((arr)[0]))

#ifdef __cplusplus
extern "C" {
#endif

/*
 * display hardware IP limits.
 *
 * MAX_GROUPS:  up to 4 hardware blending layers (groups).
 * WINDOW_MAX:  up to 4 rectangular overlay windows per group.
 * MAX_LAYERS:  16 virtual layers (= MAX_GROUPS × WINDOW_MAX).
 */
#define MPP_DISP_MAX_LAYERS              16
#define MPP_DISP_WINDOW_MAX              4
#define MPP_DISP_MAX_GROUPS              4

/* Default DRM device node */
#define MPP_DISP_DEFAULT_DRM_NODE	"/dev/dri/card0"

/* Default IPC socket path (auto-detect mode) */
#define MPP_DISP_DEFAULT_SOCK_PATH	"/tmp/mpp_disp_server.sock"

#include "util/buffer.h"

/* Forward declarations -- full definitions in their respective headers */
struct mpp_disp_planner;       /* planner/mpp_disp_planner.h */
struct mpp_disp_shm_header;    /* ipc/mpp_disp_protocol.h    */

struct mpp_disp_output {
	struct mpp_disp_device *device;
	uint32_t crtc_id;
	int crtc_index;
	struct mpp_disp_layer **layers;
	int num_layers;
	int max_layers;

	/* Planner for this output (created at create_output) */
	struct mpp_disp_planner *planner;
};

/* Per-output async in-flight slot (indexed by crtc_index) */
struct mpp_disp_async_slot {
	enum mpp_disp_async_mode mode;      /* NONE / EVENTFD / CALLBACK */
	struct mpp_disp_output *output;
	int event_fd;                       /* -1 if none */
	mpp_disp_commit_cb_fn cb;
	void *cb_data;
	uint32_t req_seq;                   /* submission sequence */
	bool sync_in_flight;                /* sync commit occupies this output */
	struct mpp_disp_direct_ctx *direct; /* Direct: per-commit context */
};

/* Direct-mode per-commit context, passed as drmModeAtomicCommit user_data */
struct mpp_disp_direct_ctx {
	struct mpp_disp_device *dev;
	struct mpp_disp_async_slot *slot;
	drmModeAtomicReq *req;
};

/**
 * struct mpp_disp_plane_info - Hardware plane information
 * @plane_id: Plane ID
 * @possible_crtcs: Bitmask of possible CRTCs
 * @layer_id: Hardware layer group this plane belongs to (from kernel private prop)
 * @rect_zpos: Rect slot index within the hardware layer (0-3, from kernel private prop)
 * @is_primary: True for the primary layer's rect0 (DRM "type" property)
 * @formats: Pixel formats this plane accepts, as reported by the kernel
 * @nr_formats: Number of entries in @formats
 */
struct mpp_disp_plane_info {
	uint32_t plane_id;
	uint32_t possible_crtcs;
	uint8_t layer_id;
	int8_t  rect_zpos;
	bool    is_primary;
	const uint32_t *formats;
	uint32_t nr_formats;
};

/**
 * struct mpp_disp_plane_prop_cache - Per-plane DRM property ID cache
 * @plane_id:  Plane ID (lookup key)
 * @crtc_id..zpos: Cached DRM property IDs for this plane
 *
 * Built once at device init; used by both direct mode commit path
 * and IPC server batch commit to avoid per-frame GetProperty ioctls.
 */
struct mpp_disp_plane_prop_cache {
	uint32_t plane_id;
	uint32_t crtc_id;
	uint32_t fb_id;
	uint32_t crtc_x, crtc_y, crtc_w, crtc_h;
	uint32_t src_x, src_y, src_w, src_h;
	uint32_t zpos;
	/* ArtInChip custom rect z-order property */
	uint32_t rect_zpos;
	/* ArtInChip per-plane alpha props (0 when plane has none) */
	uint32_t alpha_en;
	uint32_t alpha_mode;
	uint32_t global_alpha;
	uint32_t blend_mode;
};

/**
 * struct mpp_disp_device - Device object
 * @drm_fd: DRM file descriptor (DIRECT only; IPC: -1)
 * @resources: DRM resources (DIRECT only; IPC: NULL)
 * @prop_cache: Per-plane property ID cache (built at init, indexed by plane)
 * @prop_cache_count: Number of entries in @prop_cache
 * @planes: Array of plane information
 * @num_planes: Number of planes
 * @plane_res: Resident drmModePlane objects, same length as @planes
 * @outputs: Array of outputs
 * @num_outputs: Number of outputs
 * @crtc_ids: CRTC list (DIRECT from drmModeRes; IPC from server registration)
 * @crtc_sizes: Screen size per CRTC, parallel to @crtc_ids (zero if unknown)
 * @num_crtcs: Number of CRTCs
 * @commit_mode: Commit execution mode (direct or IPC)
 * @executor: Commit executor vtable (internal use)
 * @ipc_sock: Unix socket file descriptor (IPC mode only)
 * @client_id: Assigned client ID from server (0 if not registered)
 * @seq_num: Next sequence number for requests
 * @async: Async commit state (in-flight tracking + completion thread)
 */
struct mpp_disp_device {
	int drm_fd;
	drmModeRes *resources;
	struct mpp_disp_plane_prop_cache *prop_cache;
	int prop_cache_count;
	struct mpp_disp_plane_info *planes;
	int num_planes;
	drmModePlane **plane_res;
	struct mpp_disp_output **outputs;
	int num_outputs;

	/* CRTC list (DIRECT from drmModeRes; IPC from server registration) */
	uint32_t crtc_ids[MPP_DISP_MAX_CRTCS];
	struct mpp_size crtc_sizes[MPP_DISP_MAX_CRTCS];
	int num_crtcs;

	/* IPC mode support */
	enum mpp_disp_commit_mode commit_mode;
	struct commit_executor *executor;
	int ipc_sock;

	/* IPC Client registration */
	uint32_t client_id;       /* Assigned by server, 0 if not registered */
	uint32_t seq_num;         /* Monotonically increasing sequence number */
	int commit_eventfds[MPP_DISP_MAX_CRTCS]; /* per-CRTC back-pressure, -1 */

	/* Serialize IPC synchronous commits (single response stream) */
	pthread_mutex_t ipc_sync_lock;

	/* Shared memory (IPC mode, client-side) */
	int shm_fd;               /* shm_open fd */
	struct mpp_disp_shm_header *shm_header;

	/* Framebuffer cache (DIRECT mode keyed by fd[0]) */
	struct mpp_list fb_list;

	/* Async commit state (per-output in-flight slots + completion thread) */
	struct {
		pthread_mutex_t lock;
		struct mpp_disp_async_slot slots[MPP_DISP_MAX_CRTCS];

		/* Completion thread (lazy-created on first Direct async commit) */
		pthread_t thread;
		bool thread_running;
		int pipe[2];                        /* Exit signal pipe */
		int wakeup_fd;                      /* eventfd: main→thread wakeup */
		bool running;                       /* Thread exit flag */
	} async;
};

/* Internal helper function declarations */
uint32_t mpp_disp_get_prop_id(int drm_fd,
			    uint32_t plane_id,
			    const char *name);
void mpp_disp_output_swap_state(struct mpp_disp_output *output);
int mpp_disp_probe_crtc_sizes(int drm_fd, drmModeRes *res,
			      struct mpp_size *sizes, int max);

#ifdef __cplusplus
}
#endif

#endif /* _MPP_DISP_INTERNAL_H_ */
