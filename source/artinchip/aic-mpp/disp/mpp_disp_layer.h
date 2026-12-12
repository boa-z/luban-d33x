/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 */

#ifndef _MPP_DISP_LAYER_H_
#define _MPP_DISP_LAYER_H_

#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <video/mpp_types.h>

/**
 * DOC: overview
 *
 * MPP Display - Layer State & Layer Object
 *
 * This header is the single source of truth for layer state and the layer
 * object.  It is deliberately lightweight — no DRM headers, no pthread —
 * so that the IPC protocol layer (mpp_disp_protocol.h) can include it
 * without pulling in the full device/CRTC/plane machinery.
 */

/* Forward declarations */
struct mpp_disp_output;
struct util_fb_cache_entry;

/* Resource limits (needed by shm layout in protocol.h) */
#define MPP_DISP_MAX_LAYERS_PER_OUTPUT   16
#define MPP_DISP_MAX_OUTPUTS_PER_REQ     2
#define MPP_DISP_MAX_CRTCS               2

/**
 * struct mpp_disp_layer_state - Unified layer state
 *
 * This is the single source of truth for layer properties.
 * Used as: runtime state, IPC wire format, and shared memory format.
 * Naturally aligned for reliable memcmp diff and shm placement.
 */
struct mpp_disp_layer_state {
	/* Geometry: destination on CRTC */
	int32_t  crtc_x, crtc_y;
	uint32_t crtc_w, crtc_h;

	/* Geometry: source crop, 16.16 fixed-point */
	uint32_t src_x, src_y, src_w, src_h;

	/* Z-order */
	int32_t  zpos;

	/* Buffer metadata */
	uint32_t buf_width, buf_height;
	uint32_t buf_format;      /* DRM fourcc */
	uint32_t buf_stride[4];   /* per-plane stride in bytes */

	/* State flags bitmask */
	uint32_t flags;

	/* Blend mode */
	uint32_t blend_mode;

	/* Layer-wide alpha blending (ArtInChip alpha props):
	 * alpha_mode: 0 = per-pixel alpha, 1 = global alpha, 2 = mixder
	 * (value matches the artinchip alpha_mode plane property) */
	uint32_t alpha_enable;
	uint32_t alpha_mode;
	uint32_t alpha_value;   /* 0..255 when alpha_enable */

	/* Hardware layer pinning.  When pin_hw_layer is true the layer must
	 * be placed on the hardware group whose layer_id is hw_layer_id.
	 * pin_hw_layer == false means the planner may use any group. */
	bool    pin_hw_layer;
	uint8_t hw_layer_id;
};

/* State flags (bitmask) */
#define MPP_DISP_STATE_FLAG_ENABLED    (1u << 1)

/* Auto diff: committed vs pending */
static inline bool _state_diff(const struct mpp_disp_layer_state *committed,
			       const struct mpp_disp_layer_state *pending)
{
	/* Geometry: crtc_* + src_* 8 fields = 32 bytes */
	if (memcmp(&committed->crtc_x, &pending->crtc_x, 8 * sizeof(uint32_t)))
		return true;

	if (committed->zpos != pending->zpos)
		return true;

	/* Buffer metadata: buf_width..buf_stride[3] = 7 fields */
	if (memcmp(&committed->buf_width, &pending->buf_width, 7 * sizeof(uint32_t)))
		return true;

	if (committed->flags != pending->flags)
		return true;

	if (committed->blend_mode != pending->blend_mode)
		return true;

	if (committed->alpha_enable != pending->alpha_enable ||
	    committed->alpha_mode != pending->alpha_mode ||
	    committed->alpha_value != pending->alpha_value)
		return true;

	if (committed->pin_hw_layer != pending->pin_hw_layer ||
	    committed->hw_layer_id != pending->hw_layer_id)
		return true;

	return false;
}

/**
 * struct mpp_disp_layer - Virtual layer object (Wayland double-buffered model)
 * @output: Pointer to the output this layer belongs to
 * @pending: State being built by set_property/configure (not yet displayed)
 * @committed: State currently on display (or last successfully committed)
 * @fb_entry: Client-side cached fb entry (NULL if using direct fb_id/gem_handle)
 * @ipc_buf: IPC client buffer for SCM_RIGHTS fd transfer
 * @fb_id: DRM framebuffer ID (used directly by server-side or as fallback)
 * @gem_handle: DRM GEM handle (used directly by server-side or as fallback)
 * @assigned_plane_id: ID of the assigned hardware plane
 * @client_id: Server-side owning client ID (0 if unassigned)
 * @fb_changed: Set when a new DMA-BUF is imported; cleared on successful commit
 */
struct mpp_disp_layer {
	struct mpp_disp_output *output;

	/* Double-buffered state (Wayland model) */
	struct mpp_disp_layer_state pending;
	struct mpp_disp_layer_state committed;

	/* DRM resources */
	struct util_fb_cache_entry *fb_entry;   /* DIRECT: cache entry pointer */
	struct mpp_buf ipc_buf;                 /* IPC client: buffer for SCM_RIGHTS */
	uint32_t fb_id;
	uint32_t gem_handle;
	uint32_t assigned_plane_id;
	uint32_t client_id;            /* Server-side: owning client, 0 = none */

	/* Set when a new DMA-BUF is imported; cleared on successful commit */
	bool fb_changed;
};

/* Inline accessor functions */

static inline bool mpp_disp_layer_is_enabled(const struct mpp_disp_layer *layer)
{
	return !!(layer->pending.flags & MPP_DISP_STATE_FLAG_ENABLED);
}

static inline int32_t mpp_disp_layer_get_zpos(const struct mpp_disp_layer *layer)
{
	return layer->pending.zpos;
}

/* Internal lifecycle */
void mpp_disp_layer_destroy(struct mpp_disp_layer *layer);

#endif /* _MPP_DISP_LAYER_H_ */
