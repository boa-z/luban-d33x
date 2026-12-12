/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 */

#ifndef __MPP_DISP_PLANNER_H__
#define __MPP_DISP_PLANNER_H__

#include <stdbool.h>
#include <stdint.h>
#include "mpp_disp_internal.h"

/*
 * Allocation result for a single hardware layer group.
 * Populated by the planner, consumed by the commit path.
 * plane_ids are embedded so callers do NOT need hw_groups.
 *
 * window_indices[w] is an index into the output's layers[] array
 * that was passed to mpp_disp_planner_allocate(). A value of -1 means
 * the window slot is unused.
 */
struct mpp_disp_group_config {
	bool active;
	int layer_id;
	uint32_t format;
	float scale_x, scale_y;
	bool alpha_blend;
	int nr_windows;
	int window_indices[MPP_DISP_WINDOW_MAX];
	int rect_zpos[MPP_DISP_WINDOW_MAX];
	uint32_t plane_ids[MPP_DISP_WINDOW_MAX];
};

/* Opaque planner handle -- all fields are private in the .c file */
struct mpp_disp_planner;

/**
 * mpp_disp_planner_create - Create a planner for a specific CRTC
 * @planes:       Array of plane info (must stay valid for the planner's lifetime)
 * @num_planes:   Number of entries in @planes
 * @crtc_index:   CRTC index to filter planes by possible_crtcs
 *
 * Pre-builds hardware layer groups internally from @planes filtered
 * by possible_crtcs matching @crtc_index.
 *
 * Return: planner handle, or NULL on failure.
 */
struct mpp_disp_planner *
mpp_disp_planner_create(struct mpp_disp_plane_info *planes, int num_planes,
		       int crtc_index);

/**
 * mpp_disp_planner_destroy - Destroy a planner instance
 * @planner: Planner to destroy
 */
void mpp_disp_planner_destroy(struct mpp_disp_planner *planner);

/**
 * mpp_disp_planner_allocate - Run full allocation for one commit frame
 * @planner: Planner instance
 * @output:  Output whose layers need allocation
 *
 * Internally collects enabled layers from output->layers[], sorts by
 * zpos ascending (original index as tie-break), runs an exact DP over
 * (layer prefix, used-group mask), and writes back assigned_plane_id
 * to each allocated layer.
 *
 * After return, get_configs() provides the result. prev_configs is
 * NOT modified -- the caller must call commit() after a successful
 * DRM commit to advance the baseline.
 *
 * Pure algorithm, no heap allocation. The state space is bounded by
 * MPP_DISP_MAX_LAYERS * 2^MPP_DISP_MAX_GROUPS.
 *
 * Return: number of active groups on success,
 *         -ENOSPC if no assignment can fit all layers,
 *         -EINVAL on invalid arguments.
 */
int mpp_disp_planner_allocate(struct mpp_disp_planner *planner,
			     struct mpp_disp_output *output);

/**
 * mpp_disp_planner_get_configs - Get current allocation result
 * @planner: Planner instance
 *
 * Returns group configs from the most recent allocate() call.
 * Array length is MPP_DISP_MAX_GROUPS and is indexed by hardware
 * layer_id: configs[i] describes layer_id == i.  Active slots may be
 * sparse (a board layer-mask can expose only some groups).  Inactive
 * slots have configs[i].active == false.
 *
 * Configs include plane_ids and window_indices -- the caller does NOT
 * need hw_groups.
 *
 * The returned pointer is valid until the next allocate() or destroy().
 *
 * Return: pointer to internal configs array (read-only).
 */
const struct mpp_disp_group_config *
mpp_disp_planner_get_configs(struct mpp_disp_planner *planner);

/**
 * mpp_disp_planner_get_prev_configs - Get previous frame's committed configs
 * @planner: Planner instance
 *
 * Returns the baseline from the last successful commit().
 * Used by the commit path for per-plane change detection.
 *
 * The returned pointer is valid until the next commit() or destroy().
 *
 * Return: pointer to internal prev_configs array (read-only).
 */
const struct mpp_disp_group_config *
mpp_disp_planner_get_prev_configs(struct mpp_disp_planner *planner);

/**
 * mpp_disp_planner_commit - Promote current configs as the new baseline
 * @planner: Planner instance
 *
 * Copies configs to prev_configs. Must be called AFTER a successful
 * DRM atomic commit. On commit failure, do NOT call this function --
 * prev_configs retains the last successfully displayed baseline.
 *
 * The separation between allocate() and commit() exists because
 * the planner cannot know the DRM commit result -- the commit path
 * owns that decision.
 */
void mpp_disp_planner_commit(struct mpp_disp_planner *planner);

#endif /* __MPP_DISP_PLANNER_H__ */
