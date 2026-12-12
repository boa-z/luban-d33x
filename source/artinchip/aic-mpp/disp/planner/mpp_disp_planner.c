/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 */

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <drm/drm_fourcc.h>

#include "mpp_disp_internal.h"
#include "mpp_disp_planner.h"
#include "util/format.h"

/*
 * Hardware capability table.
 *
 * Kept in sync with the kernel's layer_descs[] in
 * source/linux-6.6/drivers/gpu/drm/artinchip/dss/artinchip_plane.c:
 * L0/L1 have a scaler, L2/L3 do not.  Formats still come from the DRM
 * plane's format list; this table only answers scaler presence.
 */
static const uint32_t _max_scaler_width[MPP_DISP_MAX_GROUPS] = {
	2560, 2048, 0, 0
};

#define SCALER_MIN_FACTOR	(1u << 11)	/* 1/32 in 16.16 */
#define SCALER_MAX_FACTOR	(1u << 21)	/* 32 in 16.16 */

#define DP_INF			0x7f

/*
 * Pre-built hardware layer group.  hw_groups[] is indexed by layer_id.
 */
struct mpp_disp_hw_group {
	bool present;
	int layer_id;
	int nr_planes;
	const struct mpp_disp_plane_info *planes[MPP_DISP_WINDOW_MAX];
	uint32_t max_scaler_width;
	bool is_primary;
};

/*
 * Per-layer planner input, computed once per allocate().
 */
struct mpp_disp_layer_info {
	struct mpp_disp_layer *layer;
	int orig_index;
	uint32_t format;
	uint32_t factor_h;
	uint32_t factor_v;
	bool needs_scaler;
	bool pin;
	uint8_t pin_layer_id;
	uint32_t blend_mode;
	uint32_t alpha_enable;
	const struct util_format_info *fmt_info;
};

/*
 * One contiguous z-order segment assigned to one hardware group.
 */
struct mpp_disp_segment {
	int layer_id;
	int start;
	int len;
	uint32_t format;
	uint32_t factor_h;
	uint32_t factor_v;
	uint32_t blend_mode;
};

struct layer_sort_pair {
	struct mpp_disp_layer *layer;
	int orig_index;
};

struct mpp_disp_dp_choice {
	int8_t group;
	uint8_t len;
};

struct mpp_disp_planner {
	/* hw_groups[layer_id] is present when the board exposes that group. */
	struct mpp_disp_hw_group hw_groups[MPP_DISP_MAX_GROUPS];
	int nr_groups;

	/* configs[layer_id] describes hardware group layer_id. */
	struct mpp_disp_group_config configs[MPP_DISP_MAX_GROUPS];
	struct mpp_disp_group_config prev_configs[MPP_DISP_MAX_GROUPS];
};

static int _compare_zpos(const void *a, const void *b)
{
	const struct layer_sort_pair *pa = a;
	const struct layer_sort_pair *pb = b;
	int32_t za = mpp_disp_layer_get_zpos(pa->layer);
	int32_t zb = mpp_disp_layer_get_zpos(pb->layer);

	if (za < zb)
		return -1;
	if (za > zb)
		return 1;
	if (pa->orig_index < pb->orig_index)
		return -1;
	if (pa->orig_index > pb->orig_index)
		return 1;
	return 0;
}

static inline uint32_t _align_up(uint32_t v, uint32_t align)
{
	return (v + align - 1) & ~(align - 1);
}

/*
 * Mirror the kernel's plane_scale_factor(): 16.16 source/destination ratio.
 */
static uint32_t _plane_scale_factor(uint32_t src, uint32_t dst)
{
	uint64_t temp = (uint64_t)src << 16;

	temp += dst >> 1;
	return (uint32_t)(temp / dst);
}

static bool _group_check_format(const struct mpp_disp_hw_group *g,
				uint32_t format)
{
	const struct mpp_disp_plane_info *p = g->planes[0];
	uint32_t i;

	for (i = 0; i < p->nr_formats; i++) {
		if (p->formats[i] == format)
			return true;
	}
	return false;
}

static int _build_hw_groups(struct mpp_disp_plane_info *planes, int num_planes,
			    int crtc_index, struct mpp_disp_hw_group *groups)
{
	int nr_groups = 0;
	int i;

	memset(groups, 0, MPP_DISP_MAX_GROUPS * sizeof(*groups));

	for (i = 0; i < num_planes; i++) {
		struct mpp_disp_plane_info *plane = &planes[i];
		struct mpp_disp_hw_group *grp;
		int insert_at;

		if (!(plane->possible_crtcs & (1u << crtc_index)))
			continue;

		if (plane->layer_id >= MPP_DISP_MAX_GROUPS) {
			DISP_WARN("Plane %u: layer_id %u out of range\n",
				  plane->plane_id, (unsigned)plane->layer_id);
			continue;
		}

		grp = &groups[plane->layer_id];
		if (!grp->present) {
			grp->present = true;
			grp->layer_id = plane->layer_id;
			grp->max_scaler_width =
				_max_scaler_width[plane->layer_id];
			nr_groups++;
		}

		if (plane->is_primary)
			grp->is_primary = true;

		if (grp->nr_planes >= MPP_DISP_WINDOW_MAX) {
			DISP_WARN("Plane %u: group L%u already has %d rects\n",
				  plane->plane_id, (unsigned)plane->layer_id,
				  grp->nr_planes);
			continue;
		}

		/*
		 * Keep a stable plane order.  rect_zpos is writable by the
		 * commit path and may not be the physical slot after a
		 * previous run, so break ties by plane_id.
		 */
		insert_at = grp->nr_planes;
		for (int k = 0; k < grp->nr_planes; k++) {
			if (plane->rect_zpos < grp->planes[k]->rect_zpos ||
			    (plane->rect_zpos == grp->planes[k]->rect_zpos &&
			     plane->plane_id < grp->planes[k]->plane_id)) {
				insert_at = k;
				break;
			}
		}
		for (int k = grp->nr_planes; k > insert_at; k--)
			grp->planes[k] = grp->planes[k - 1];
		grp->planes[insert_at] = plane;
		grp->nr_planes++;
	}

	return nr_groups;
}

static int _prepare_layers(struct mpp_disp_planner *planner,
			   const struct layer_sort_pair *pairs, int nr_layers,
			   struct mpp_disp_layer_info *infos)
{
	int i;

	for (i = 0; i < nr_layers; i++) {
		struct mpp_disp_layer *layer = pairs[i].layer;
		struct mpp_disp_layer_state *st = &layer->pending;
		const struct util_format_info *finfo;
		struct mpp_disp_layer_info *info = &infos[i];
		struct mpp_disp_hw_group *pin_group;
		uint32_t src_w, src_h, hsub, vsub;

		finfo = util_format_lookup_drm(st->buf_format);
		if (!finfo) {
			DISP_ERR("layer zpos=%d: unsupported format 0x%08x\n",
				 st->zpos, st->buf_format);
			return -EINVAL;
		}

		if (!st->crtc_w || !st->crtc_h) {
			DISP_ERR("layer zpos=%d: invalid dst size %ux%u\n",
				 st->zpos, st->crtc_w, st->crtc_h);
			return -EINVAL;
		}

		hsub = finfo->hsub ? finfo->hsub : 1;
		vsub = finfo->vsub ? finfo->vsub : 1;

		/*
		 * artinchip_plane_atomic_check() rejects a source width/height
		 * that is not a multiple of hsub/vsub.  The driver also rounds
		 * unaligned source x/y down in atomic_update, which would
		 * silently shift the crop.  Reject both here so a plan that
		 * passes allocation cannot fail or move in the kernel.
		 */
		if ((st->src_x & ((hsub << 16) - 1)) ||
		    (st->src_y & ((vsub << 16) - 1)) ||
		    (st->src_w & ((hsub << 16) - 1)) ||
		    (st->src_h & ((vsub << 16) - 1))) {
			DISP_ERR("layer zpos=%d: src [%u,%u %ux%u] violates %ux%u alignment\n",
				 st->zpos, st->src_x >> 16, st->src_y >> 16,
				 st->src_w >> 16, st->src_h >> 16, hsub, vsub);
			return -EINVAL;
		}

		src_w = st->src_w ? (st->src_w >> 16) : st->buf_width;
		src_h = st->src_h ? (st->src_h >> 16) : st->buf_height;
		src_w &= ~(hsub - 1);
		src_h &= ~(vsub - 1);
		if (!src_w || !src_h) {
			DISP_ERR("layer zpos=%d: invalid src size %ux%u\n",
				 st->zpos, src_w, src_h);
			return -EINVAL;
		}

		info->layer = layer;
		info->orig_index = pairs[i].orig_index;
		info->format = st->buf_format;
		info->factor_h = _plane_scale_factor(src_w, st->crtc_w);
		info->factor_v = _plane_scale_factor(src_h, st->crtc_h);
		info->needs_scaler =
			(finfo->is_yuv && st->buf_format != DRM_FORMAT_YUV444) ||
			src_w != st->crtc_w || src_h != st->crtc_h;
		info->pin = st->pin_hw_layer;
		info->pin_layer_id = st->hw_layer_id;
		info->blend_mode = st->blend_mode;
		info->alpha_enable = st->alpha_enable;
		info->fmt_info = finfo;

		if (!info->pin)
			continue;

		if (info->pin_layer_id >= MPP_DISP_MAX_GROUPS ||
		    !planner->hw_groups[info->pin_layer_id].present) {
			DISP_ERR("layer zpos=%d: pinned group L%u not present\n",
				 st->zpos, (unsigned)info->pin_layer_id);
			return -ENOSPC;
		}

		pin_group = &planner->hw_groups[info->pin_layer_id];
		if (!_group_check_format(pin_group, info->format)) {
			DISP_ERR("layer zpos=%d: pinned L%u rejects format 0x%08x\n",
				 st->zpos, (unsigned)info->pin_layer_id,
				 info->format);
			return -ENOSPC;
		}

		if (info->needs_scaler) {
			if (!pin_group->max_scaler_width) {
				DISP_ERR("layer zpos=%d: pinned L%u has no scaler\n",
					 st->zpos, (unsigned)info->pin_layer_id);
				return -ENOSPC;
			}
			if (info->factor_h < SCALER_MIN_FACTOR ||
			    info->factor_h > SCALER_MAX_FACTOR ||
			    info->factor_v < SCALER_MIN_FACTOR ||
			    info->factor_v > SCALER_MAX_FACTOR) {
				DISP_ERR("layer zpos=%d: pinned L%u scale out of range\n",
					 st->zpos, (unsigned)info->pin_layer_id);
				return -ENOSPC;
			}
		}
	}

	return 0;
}

static bool _same_group_key(const struct mpp_disp_layer_info *a,
			    const struct mpp_disp_layer_info *b)
{
	return a->format == b->format &&
	       a->factor_h == b->factor_h &&
	       a->factor_v == b->factor_v &&
	       a->blend_mode == b->blend_mode &&
	       a->alpha_enable == b->alpha_enable;
}

static bool _chunk_compatible(const struct mpp_disp_layer_info *infos,
			      int start, int len)
{
	for (int i = start + 1; i < start + len; i++) {
		if (!_same_group_key(&infos[start], &infos[i]))
			return false;
	}
	return true;
}

static bool _chunk_pin_allows(const struct mpp_disp_layer_info *infos,
			      int start, int len, int layer_id)
{
	for (int i = start; i < start + len; i++) {
		if (infos[i].pin && infos[i].pin_layer_id != layer_id)
			return false;
	}
	return true;
}

static bool _group_accepts(const struct mpp_disp_hw_group *g,
			   const struct mpp_disp_layer_info *infos,
			   int start, int len)
{
	int64_t left = INT64_MAX, right = INT64_MIN;
	uint32_t hsub;
	uint64_t bbox_w, scaler_w;

	if (len > g->nr_planes)
		return false;

	for (int i = start; i < start + len; i++) {
		if (!_group_check_format(g, infos[i].format))
			return false;
	}

	if (!infos[start].needs_scaler)
		return true;

	if (!g->max_scaler_width)
		return false;
	if (infos[start].factor_h < SCALER_MIN_FACTOR ||
	    infos[start].factor_h > SCALER_MAX_FACTOR ||
	    infos[start].factor_v < SCALER_MIN_FACTOR ||
	    infos[start].factor_v > SCALER_MAX_FACTOR)
		return false;

	/*
	 * The scaler is layer-wide: the kernel checks the bounding box of
	 * all rects, not each rect's source width.
	 */
	for (int i = start; i < start + len; i++) {
		int64_t x = infos[i].layer->pending.crtc_x;
		int64_t w = infos[i].layer->pending.crtc_w;

		if (x < left)
			left = x;
		if (x + w > right)
			right = x + w;
	}

	bbox_w = (uint64_t)(right - left);
	scaler_w = ((bbox_w * infos[start].factor_h + 32768) >> 16);
	hsub = infos[start].fmt_info->hsub ? infos[start].fmt_info->hsub : 1;
	scaler_w = _align_up((uint32_t)scaler_w, hsub);

	return scaler_w <= g->max_scaler_width;
}

/*
 * Exact DP over (processed layer prefix, used-group mask).
 *
 * A hardware group occupies one contiguous slot in the composition
 * order, so each group may host at most one contiguous segment.
 */
static int _dp_plan(struct mpp_disp_planner *planner,
		    const struct mpp_disp_layer_info *infos, int nr_layers,
		    struct mpp_disp_segment *segments, int *nr_active)
{
	int dp[MPP_DISP_MAX_LAYERS + 1][1 << MPP_DISP_MAX_GROUPS];
	struct mpp_disp_dp_choice choice[MPP_DISP_MAX_LAYERS + 1]
					   [1 << MPP_DISP_MAX_GROUPS];
	int best = DP_INF;
	int best_mask = 0;
	int i, mask, g;

	for (i = 0; i <= nr_layers; i++) {
		for (mask = 0; mask < (1 << MPP_DISP_MAX_GROUPS); mask++)
			dp[i][mask] = DP_INF;
	}
	memset(choice, 0, sizeof(choice));
	dp[0][0] = 0;

	for (i = 0; i < nr_layers; i++) {
		for (mask = 0; mask < (1 << MPP_DISP_MAX_GROUPS); mask++) {
			if (dp[i][mask] == DP_INF)
				continue;

			for (g = 0; g < MPP_DISP_MAX_GROUPS; g++) {
				int max_len, len;

				if (!planner->hw_groups[g].present)
					continue;
				if (mask & (1 << g))
					continue;

				max_len = nr_layers - i;
				if (max_len > MPP_DISP_WINDOW_MAX)
					max_len = MPP_DISP_WINDOW_MAX;
				if (max_len > planner->hw_groups[g].nr_planes)
					max_len = planner->hw_groups[g].nr_planes;

				for (len = max_len; len >= 1; len--) {
					int nm;

					if (!_chunk_compatible(infos, i, len))
						continue;
					if (!_chunk_pin_allows(infos, i, len, g))
						continue;
					if (!_group_accepts(&planner->hw_groups[g],
							    infos, i, len))
						continue;

					nm = mask | (1 << g);
					if (dp[i][mask] + 1 < dp[i + len][nm]) {
						dp[i + len][nm] = dp[i][mask] + 1;
						choice[i + len][nm].group = (int8_t)g;
						choice[i + len][nm].len = (uint8_t)len;
					}
				}
			}
		}
	}

	for (mask = 0; mask < (1 << MPP_DISP_MAX_GROUPS); mask++) {
		if (dp[nr_layers][mask] < best) {
			best = dp[nr_layers][mask];
			best_mask = mask;
		}
	}

	if (best == DP_INF) {
		DISP_ERR("no feasible layer assignment for %d layers\n",
			 nr_layers);
		return -ENOSPC;
	}

	/*
	 * Primary preference only applies when the solution uses exactly
	 * one group; a hard pin always wins over this preference.
	 */
	if (best == 1) {
		for (g = 0; g < MPP_DISP_MAX_GROUPS; g++) {
			int pm;

			if (!planner->hw_groups[g].present ||
			    !planner->hw_groups[g].is_primary)
				continue;
			pm = 1 << g;
			if (dp[nr_layers][pm] == 1) {
				best_mask = pm;
				break;
			}
		}
	}

	i = nr_layers;
	mask = best_mask;
	for (int k = best - 1; k >= 0; k--) {
		struct mpp_disp_dp_choice c = choice[i][mask];
		int start;

		if (!c.len) {
			DISP_ERR("planner DP reconstruction failed\n");
			return -ENOSPC;
		}

		start = i - c.len;
		segments[k].layer_id = c.group;
		segments[k].start = start;
		segments[k].len = c.len;
		segments[k].format = infos[start].format;
		segments[k].factor_h = infos[start].factor_h;
		segments[k].factor_v = infos[start].factor_v;
		segments[k].blend_mode = infos[start].blend_mode;

		i = start;
		mask &= ~(1 << c.group);
	}

	if (i != 0) {
		DISP_ERR("planner DP reconstruction left %d layers\n", i);
		return -ENOSPC;
	}

	*nr_active = best;
	return 0;
}

static void _fill_configs(struct mpp_disp_planner *planner,
			  const struct mpp_disp_layer_info *infos,
			  const struct mpp_disp_segment *segments,
			  int nr_active)
{
	memset(planner->configs, 0, sizeof(planner->configs));

	for (int k = 0; k < nr_active; k++) {
		const struct mpp_disp_segment *seg = &segments[k];
		struct mpp_disp_group_config *cfg =
			&planner->configs[seg->layer_id];
		const struct mpp_disp_hw_group *grp =
			&planner->hw_groups[seg->layer_id];

		cfg->active = true;
		cfg->layer_id = seg->layer_id;
		cfg->format = seg->format;
		cfg->scale_x = seg->factor_h / 65536.0f;
		cfg->scale_y = seg->factor_v / 65536.0f;
		cfg->alpha_blend =
			(seg->blend_mode == MPP_DISP_BLEND_COVERAGE);
		cfg->nr_windows = seg->len;

		for (int w = 0; w < seg->len; w++) {
			cfg->window_indices[w] =
				infos[seg->start + w].orig_index;
			cfg->rect_zpos[w] = w;
			cfg->plane_ids[w] = grp->planes[w]->plane_id;
		}
	}
}

/*
 * Public API
 */
struct mpp_disp_planner *
mpp_disp_planner_create(struct mpp_disp_plane_info *planes, int num_planes,
		       int crtc_index)
{
	struct mpp_disp_planner *planner;

	if (!planes) {
		DISP_ERR("Invalid parameter: planes is NULL\n");
		return NULL;
	}

	planner = calloc(1, sizeof(*planner));
	if (!planner) {
		DISP_ERR("Failed to allocate planner\n");
		return NULL;
	}

	planner->nr_groups = _build_hw_groups(planes, num_planes, crtc_index,
					      planner->hw_groups);

	DISP_INFO("Planner created: crtc_index=%d, groups=%d\n",
		  crtc_index, planner->nr_groups);

	return planner;
}

void mpp_disp_planner_destroy(struct mpp_disp_planner *planner)
{
	if (!planner)
		return;

	free(planner);
}

int mpp_disp_planner_allocate(struct mpp_disp_planner *planner,
			      struct mpp_disp_output *output)
{
	struct layer_sort_pair pairs[MPP_DISP_MAX_LAYERS];
	struct mpp_disp_layer_info infos[MPP_DISP_MAX_LAYERS];
	struct mpp_disp_segment segments[MPP_DISP_MAX_LAYERS];
	int nr_layers = 0;
	int nr_active = 0;
	int ret;
	int i;

	if (!planner || !output) {
		DISP_ERR("Invalid parameter: planner=%p, output=%p\n",
			 planner, output);
		return -EINVAL;
	}

	/* Failure and empty frames both leave every group inactive. */
	memset(planner->configs, 0, sizeof(planner->configs));

	for (i = 0; i < output->num_layers; i++) {
		struct mpp_disp_layer *l = output->layers[i];

		if (!l || !mpp_disp_layer_is_enabled(l))
			continue;
		if (nr_layers >= MPP_DISP_MAX_LAYERS) {
			DISP_ERR("too many enabled layers\n");
			return -ENOSPC;
		}
		pairs[nr_layers].layer = l;
		pairs[nr_layers].orig_index = i;
		nr_layers++;
	}

	if (nr_layers == 0)
		return 0;

	qsort(pairs, nr_layers, sizeof(pairs[0]), _compare_zpos);

	ret = _prepare_layers(planner, pairs, nr_layers, infos);
	if (ret < 0)
		return ret;

	ret = _dp_plan(planner, infos, nr_layers, segments, &nr_active);
	if (ret < 0)
		return ret;

	_fill_configs(planner, infos, segments, nr_active);

	for (i = 0; i < nr_active; i++) {
		const struct mpp_disp_segment *seg = &segments[i];
		const struct mpp_disp_hw_group *grp =
			&planner->hw_groups[seg->layer_id];

		for (int w = 0; w < seg->len; w++) {
			int idx = infos[seg->start + w].orig_index;

			output->layers[idx]->assigned_plane_id =
				grp->planes[w]->plane_id;
		}
	}

	DISP_TRACE("Planner allocate: layers=%d, active_groups=%d\n",
		   nr_layers, nr_active);
	for (i = 0; i < MPP_DISP_MAX_GROUPS; i++) {
		const struct mpp_disp_group_config *cfg = &planner->configs[i];

		if (!cfg->active)
			continue;
		DISP_TRACE("  L%d: windows=%d, format=0x%x\n",
			   cfg->layer_id, cfg->nr_windows, cfg->format);
		for (int w = 0; w < cfg->nr_windows; w++) {
			DISP_TRACE("    window[%d]: idx=%d, plane=%u, rect_zpos=%d\n",
				   w, cfg->window_indices[w],
				   cfg->plane_ids[w], cfg->rect_zpos[w]);
		}
	}

	return nr_active;
}

const struct mpp_disp_group_config *
mpp_disp_planner_get_configs(struct mpp_disp_planner *planner)
{
	if (!planner) {
		DISP_ERR("Invalid parameter: planner is NULL\n");
		return NULL;
	}

	return planner->configs;
}

const struct mpp_disp_group_config *
mpp_disp_planner_get_prev_configs(struct mpp_disp_planner *planner)
{
	if (!planner) {
		DISP_ERR("Invalid parameter: planner is NULL\n");
		return NULL;
	}

	return planner->prev_configs;
}

void mpp_disp_planner_commit(struct mpp_disp_planner *planner)
{
	if (!planner)
		return;

	memcpy(planner->prev_configs, planner->configs,
	       sizeof(planner->prev_configs));
}
