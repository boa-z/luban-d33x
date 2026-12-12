/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 */

#ifndef __MPP_DISP_CLIENT_MGR_H__
#define __MPP_DISP_CLIENT_MGR_H__

#include <stdint.h>
#include <stdbool.h>
#include <sys/types.h>

#include "mpp_list.h"
#include "mpp_disp_internal.h"
#include "../mpp_disp_protocol.h"

/**
 * DOC: overview
 *
 * MPP Display - Client Manager Interface
 */

#define MPP_DISP_CLIENT_MGR_MAX_CLIENTS	16

struct util_fb_cache_entry;

/*
 * Per-output persistent state on the server side.
 * Layers and their FB references live here across frames.
 */
struct client_output {
	uint32_t crtc_id;
	uint32_t num_layers;

	struct mpp_disp_layer layers[MPP_DISP_MAX_LAYERS_PER_OUTPUT];
	struct mpp_disp_layer *layer_ptrs[MPP_DISP_MAX_LAYERS_PER_OUTPUT];
	struct util_fb_cache_entry *fb_entries[MPP_DISP_MAX_LAYERS_PER_OUTPUT];
};

/*
 * Per-CRTC commit tracking.  One doorbell may be in flight per CRTC, so
 * two outputs of the same client can complete independently.
 */
struct client_crtc_commit {
	int      pending_crtcs;   /* remaining CRTCs for this transaction */
	bool     in_flight;
	uint32_t seq_num;
	int32_t  result;
	uint32_t flags;           /* DRM atomic flags for this commit */
	bool     mode_sync;       /* true: send COMMIT_RESPONSE; false: signal fd */
	int      notify_fd;       /* per-commit eventfd, -1 if none */
};

/*
 * Per-client state: connection, identity, SHM, persistent outputs, and
 * per-CRTC commit tracking.
 *
 * A client may have one commit in flight on each CRTC.  Completion is
 * tracked per CRTC, so outputs do not wait for each other.
 */
struct mpp_disp_client {
	int sock_fd;
	uint32_t client_id;
	bool active;

	/* Shared memory (server creates, client mmaps) */
	int shm_fd;
	char shm_name[MPP_DISP_SHM_NAME_MAX];
	struct mpp_disp_shm_header *shm_header;

	/* Per-CRTC back-pressure eventfds (indexed by crtc_index) */
	int event_fds[MPP_DISP_MAX_CRTCS];

	/* Persistent outputs indexed by crtc_index */
	struct client_output outputs[MPP_DISP_MAX_CRTCS];
	uint32_t configured_mask;

	/* Per-CRTC commit tracking */
	struct client_crtc_commit commits[MPP_DISP_MAX_CRTCS];

	/* Per-client framebuffer cache (keyed by dma-buf inode) */
	struct mpp_list fb_cache;
};

/* Client manager */
struct mpp_disp_client_mgr {
	struct mpp_disp_client clients[MPP_DISP_CLIENT_MGR_MAX_CLIENTS];
	int num_clients;
};

struct mpp_disp_client_mgr *mpp_disp_client_mgr_create(void);
void mpp_disp_client_mgr_destroy(struct mpp_disp_client_mgr *mgr);

struct mpp_disp_client *mpp_disp_client_mgr_acquire(struct mpp_disp_client_mgr *mgr,
						   int sock_fd);
void mpp_disp_client_mgr_release(struct mpp_disp_client_mgr *mgr,
				struct mpp_disp_client *client);

int mpp_disp_client_mgr_register(struct mpp_disp_client_mgr *mgr,
				struct mpp_disp_client *client);
void mpp_disp_client_mgr_unregister(struct mpp_disp_client_mgr *mgr,
				   uint32_t client_id);

struct mpp_disp_client *mpp_disp_client_mgr_get(struct mpp_disp_client_mgr *mgr,
					      uint32_t client_id);
struct mpp_disp_client *mpp_disp_client_mgr_find_by_fd(struct mpp_disp_client_mgr *mgr,
						     int sock_fd);

#endif /* __MPP_DISP_CLIENT_MGR_H__ */
