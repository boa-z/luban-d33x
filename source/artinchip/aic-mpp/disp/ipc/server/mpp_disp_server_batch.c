/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 */

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>
#include <sys/eventfd.h>
#include <drm/drm.h>
#include <drm/artinchip_drm.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#include "mpp_disp_internal.h"
#include "mpp_disp_server_batch.h"
#include "mpp_disp_client_mgr.h"
#include "mpp_disp_server.h"
#include "../mpp_disp_protocol.h"
#include "../mpp_disp_transport.h"
#include "../../planner/mpp_disp_planner.h"

/**
 * DOC: overview
 *
 * MPP Display - Server Batch Commit Processing
 *
 * Each CRTC independently tracks its line event.  When a line event
 * occurs for CRTC N, only commits targeting CRTC N are processed —
 * layers are collected, the planner allocates, and a single-CRTC
 * drmModeAtomicCommit is issued.
 *
 * Real frames commit with NONBLOCK | PAGE_FLIP_EVENT; the flip event
 * completes them.
 *
 * For doorbells that span multiple CRTCs, each CRTC enqueues
 * independently; the last one to complete notifies the client.
 */

const struct mpp_disp_plane_prop_cache *
_get_prop_cache(const struct mpp_disp_server *server, uint32_t plane_id)
{
	for (int i = 0; i < server->prop_cache_count; i++) {
		if (server->prop_cache[i].plane_id == plane_id)
			return &server->prop_cache[i];
	}
	return NULL;
}

static inline void _add_prop(drmModeAtomicReq *req, uint32_t plane_id,
			      uint32_t prop_id, uint64_t value)
{
	if (prop_id)
		drmModeAtomicAddProperty(req, plane_id, prop_id, value);
}

static int _track_plane_fb(struct mpp_disp_crtc_state *cs, uint32_t plane_id,
			   uint32_t fb_id, uint32_t gem_handle,
			   uint32_t client_id)
{
	int i;

	for (i = 0; i < MPP_DISP_MAX_PLANES_PER_CRTC; i++) {
		if (cs->plane_fb_state[i].plane_id == plane_id) {
			cs->plane_fb_state[i].fb_id      = fb_id;
			cs->plane_fb_state[i].gem_handle = gem_handle;
			cs->plane_fb_state[i].client_id  = client_id;
			return i;
		}
	}

	for (i = 0; i < MPP_DISP_MAX_PLANES_PER_CRTC; i++) {
		if (cs->plane_fb_state[i].plane_id == 0) {
			cs->plane_fb_state[i].plane_id   = plane_id;
			cs->plane_fb_state[i].fb_id      = fb_id;
			cs->plane_fb_state[i].gem_handle = gem_handle;
			cs->plane_fb_state[i].client_id  = client_id;
			return i;
		}
	}
	DISP_WARN("plane_fb_state full, plane %u not tracked\n", plane_id);
	return -1;
}

static void _add_plane_props(struct mpp_disp_server *server,
			      drmModeAtomicReq *req,
			      uint32_t plane_id,
			      const struct mpp_disp_layer_state *st,
			      uint32_t crtc_id, uint32_t fb_id,
			      int rect_zpos)
{
	const struct mpp_disp_plane_prop_cache *pc;

	pc = _get_prop_cache(server, plane_id);
	if (pc) {
		_add_prop(req, plane_id, pc->crtc_id, crtc_id);
		if (fb_id)
			_add_prop(req, plane_id, pc->fb_id, fb_id);
		_add_prop(req, plane_id, pc->crtc_x, st->crtc_x);
		_add_prop(req, plane_id, pc->crtc_y, st->crtc_y);
		_add_prop(req, plane_id, pc->crtc_w, st->crtc_w);
		_add_prop(req, plane_id, pc->crtc_h, st->crtc_h);
		_add_prop(req, plane_id, pc->src_x, st->src_x);
		_add_prop(req, plane_id, pc->src_y, st->src_y);
		_add_prop(req, plane_id, pc->src_w, st->src_w);
		_add_prop(req, plane_id, pc->src_h, st->src_h);

		/*
		 * Rect order uses the ArtInChip custom rect_zpos property.
		 * layer_zpos is left untouched so the driver keeps its
		 * DT-derived layer order (primary at slot 0).
		 */
		_add_prop(req, plane_id, pc->rect_zpos, rect_zpos);

		/* alpha_en is layer-level and must be written even when 0. */
		_add_prop(req, plane_id, pc->alpha_en, st->alpha_enable ? 1 : 0);
		_add_prop(req, plane_id, pc->alpha_mode, st->alpha_mode);
		_add_prop(req, plane_id, pc->global_alpha, st->alpha_value);
		_add_prop(req, plane_id, pc->blend_mode, st->blend_mode);
	} else {
		DISP_ERR("Failed to get cache prop\n");
	}
}

void mpp_disp_server_send_commit_response(int sock, uint32_t seq_num,
					  int32_t result)
{
	struct mpp_disp_msg_header resp_header;
	struct mpp_disp_commit_resp resp;
	int ret;

	memset(&resp, 0, sizeof(resp));
	resp.seq_num = seq_num;
	resp.result = result;

	memset(&resp_header, 0, sizeof(resp_header));
	resp_header.magic = MPP_DISP_MSG_MAGIC;
	resp_header.type = MPP_DISP_MSG_COMMIT_RESPONSE;
	resp_header.seq_num = seq_num;
	resp_header.payload_size = sizeof(resp);

	ret = mpp_disp_transport_send(sock, &resp_header, &resp,
				     sizeof(resp), NULL, 0);
	if (ret < 0)
		DISP_WARN("Failed to send commit response: %d\n", ret);
}

static bool _has_tracked_plane(const struct mpp_disp_crtc_state *cs)
{
	for (int i = 0; i < MPP_DISP_MAX_PLANES_PER_CRTC; i++) {
		if (cs->plane_fb_state[i].fb_id)
			return true;
	}

	return false;
}

/*
 * _populate_atomic_req - Build DRM atomic properties for one CRTC
 *
 * Reads the planner's group config for @cs and adds plane properties
 * (FB_ID, CRTC_*, SRC_*, zpos) into @req.
 *
 * Returns a bitmap of retained plane_fb_state slots — a clear bit marks a
 * plane that left the plan and still has to be blanked.
 */
static uint32_t _populate_atomic_req(struct mpp_disp_server *server,
				     struct mpp_disp_crtc_state *cs,
				     drmModeAtomicReq *req, bool test_only)
{
	struct mpp_disp_planner *planner = server->planners[cs->crtc_index];
	struct mpp_disp_crtc_commit_ctx *ctx = &cs->commit_ctx;
	const struct mpp_disp_group_config *cfg;
	uint32_t keep_mask = 0;

	if (!planner)
		return 0;

	cfg = mpp_disp_planner_get_configs(planner);
	if (!cfg)
		return 0;

	/*
	 * Iterate ALL groups — active configs may be non-contiguous
	 * after the capacity-aware assignment in _group_layers().
	 */
	for (int i = 0; i < MPP_DISP_MAX_GROUPS; i++) {
		if (!cfg[i].active)
			continue;

		for (int w = 0; w < cfg[i].nr_windows; w++) {
			int idx = cfg[i].window_indices[w];
			uint32_t plane_id = cfg[i].plane_ids[w];
			int slot;

			if (idx < 0 || !plane_id)
				continue;

			struct mpp_disp_layer *l = ctx->out.layers[idx];

			if (!l)
				continue;

			_add_plane_props(server, req, plane_id, &l->pending,
					 ctx->crtc_id, l->fb_id,
					 cfg[i].rect_zpos[w]);

			/*
			 * TEST_ONLY validates the request without touching the
			 * display, so the server-side plane tracking must stay
			 * exactly as the last real commit left it.
			 */
			if (!l->fb_id || test_only)
				continue;

			slot = _track_plane_fb(cs, plane_id, l->fb_id,
					       l->gem_handle, l->client_id);
			if (slot >= 0)
				keep_mask |= 1u << slot;
		}
	}

	return keep_mask;
}

/*
 * _blank_dropped_planes - Blank every plane that left this frame's plan.
 *
 * The kernel applies only the planes named in an atomic request, so a plane
 * that drops out of the plan keeps scanning its last framebuffer forever.
 * Blanking it here, inside the same request as the update, is what makes a
 * hidden layer leave the screen on the frame that hid it.
 */
static void _blank_dropped_planes(struct mpp_disp_server *server,
				  struct mpp_disp_crtc_state *cs,
				  drmModeAtomicReq *req, uint32_t keep_mask)
{
	for (int i = 0; i < MPP_DISP_MAX_PLANES_PER_CRTC; i++) {
		struct mpp_disp_plane_fb_state *st = &cs->plane_fb_state[i];
		const struct mpp_disp_plane_prop_cache *pc;

		if (!st->fb_id || (keep_mask & (1u << i)))
			continue;

		pc = _get_prop_cache(server, st->plane_id);
		if (!pc)
			continue;

		_add_prop(req, st->plane_id, pc->crtc_id, 0);
		_add_prop(req, st->plane_id, pc->fb_id, 0);

		st->fb_id      = 0;
		st->gem_handle = 0;
		st->client_id  = 0;
	}
}

/*
 * Re-light groups whose blend category changed while they stayed active.
 * LAYER_PRE_MUL_EN is only written when the driver enables a group, so a
 * blocking disable pass is required before the normal commit re-enables it.
 */
static int _relight_changed_groups(struct mpp_disp_server *server,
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

		for (int w = 0; w < prev[i].nr_windows; w++) {
			uint32_t plane_id = prev[i].plane_ids[w];
			const struct mpp_disp_plane_prop_cache *pc;

			if (!plane_id)
				continue;
			pc = _get_prop_cache(server, plane_id);
			if (!pc)
				continue;
			_add_prop(req, plane_id, pc->crtc_id, 0);
			_add_prop(req, plane_id, pc->fb_id, 0);
		}
	}

	ret = drmModeAtomicCommit(server->drm_fd, req, 0, NULL);
	drmModeAtomicFree(req);

	if (ret < 0)
		DISP_ERR("Re-light disable commit failed for CRTC: %s\n",
			 strerror(errno));

	return ret;
}

/*
 * _collect_layers_for_crtc - Gather layer pointers for one CRTC
 *
 * Iterates ALL active clients (not just the queued ones) because
 * clients without a new doorbell still have valid layers on
 * client->outputs[] that must be included in every atomic commit.
 * On CMDQ-based hardware, planes omitted from the request are
 * reset to blank — omitting a video plane when only the UI client
 * sends a doorbell would cause flickering.
 *
 * The in-flight list (cs->inflight_client_ids[]) only controls which
 * clients receive a COMMIT_RESPONSE — see _finalize_inflight.
 */
static void _collect_layers_for_crtc(struct mpp_disp_server *server,
				      int crtc_index)
{
	struct mpp_disp_crtc_state *cs = &server->crtcs[crtc_index];
	struct mpp_disp_crtc_commit_ctx *ctx = &cs->commit_ctx;
	struct mpp_disp_client_mgr *mgr = server->client_mgr;

	ctx->crtc_id        = server->drm_mode_res->crtcs[crtc_index];
	ctx->nr_active      = 0;
	ctx->out.num_layers = 0;

	for (int i = 0; i < MPP_DISP_CLIENT_MGR_MAX_CLIENTS; i++) {
		struct mpp_disp_client *client = &mgr->clients[i];

		if (!client->active || !client->shm_header)
			continue;

		if (!(client->configured_mask & (1u << crtc_index)))
			continue;

		struct client_output *co = &client->outputs[crtc_index];

		if (co->crtc_id != ctx->crtc_id)
			continue;

		for (uint32_t l = 0; l < co->num_layers; l++) {
			if (ctx->out.num_layers >= MPP_DISP_MAX_MERGED_LAYERS)
				return;
			ctx->layer_ptrs[ctx->out.num_layers++] =
				co->layer_ptrs[l];
		}
	}
}

static uint64_t _now_us(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000ULL +
	       (uint64_t)ts.tv_nsec / 1000ULL;
}

/*
 * _commit_single_crtc - Plan and submit a single CRTC
 *
 * Runs planner allocation for @crtc_index, populates an atomic request
 * for this CRTC only, and submits it.  @wait_flip is set when the commit
 * was queued and completion must come from the flip event.
 */
static int _commit_single_crtc(struct mpp_disp_server *server,
			       int crtc_index, bool *wait_flip)
{
	struct mpp_disp_crtc_state *cs = &server->crtcs[crtc_index];
	struct mpp_disp_crtc_commit_ctx *ctx = &cs->commit_ctx;
	struct mpp_disp_planner *planner = server->planners[crtc_index];
	drmModeAtomicReq *req;
	uint32_t keep_mask;
	uint32_t flags = 0;
	uint32_t token = 0;
	bool test_only;
	bool nonblock;
	int ret;

	*wait_flip = false;

	if (!planner)
		return 0;

	/*
	 * Zero layers is a normal state -- every window was hidden.  It is only
	 * skippable when the previous frame left nothing behind; otherwise the
	 * commit still has to run to blank those planes.
	 */
	if (ctx->out.num_layers == 0 && !_has_tracked_plane(cs))
		return 0;

	for (int i = 0; i < cs->num_inflight; i++) {
		struct mpp_disp_client *c;

		c = mpp_disp_client_mgr_get(server->client_mgr,
					    cs->inflight_client_ids[i]);
		if (c)
			flags |= c->commits[crtc_index].flags;
	}

	test_only = !!(flags & DRM_MODE_ATOMIC_TEST_ONLY);
	/* TEST_ONLY never applies and cannot carry PAGE_FLIP_EVENT. */
	nonblock = !test_only;

	ctx->nr_active = mpp_disp_planner_allocate(planner, &ctx->out);
	if (ctx->nr_active < 0) {
		DISP_ERR("Planner allocation failed for CRTC %u: %d\n",
			ctx->crtc_id, ctx->nr_active);
		return ctx->nr_active;
	}

	/* TEST_ONLY must not modify hardware or server-side bookkeeping. */
	if (!test_only) {
		ret = _relight_changed_groups(server,
					      mpp_disp_planner_get_configs(planner),
					      mpp_disp_planner_get_prev_configs(planner));
		if (ret < 0)
			return ret;
	}

	req = drmModeAtomicAlloc();
	if (!req)
		return -ENOMEM;

	keep_mask = _populate_atomic_req(server, cs, req, test_only);
	if (!test_only)
		_blank_dropped_planes(server, cs, req, keep_mask);

	/* libdrm returns 0 for an empty request; no flip would arrive. */
	if (drmModeAtomicGetCursor(req) == 0) {
		drmModeAtomicFree(req);
		if (!test_only)
			mpp_disp_planner_commit(planner);
		return 0;
	}

	if (nonblock) {
		flags |= DRM_MODE_ATOMIC_NONBLOCK | DRM_MODE_PAGE_FLIP_EVENT;
		token = cs->inflight_token + 1;
		if (token == 0)
			token = 1;
		cs->inflight_token = token;
	}

	ret = drmModeAtomicCommit(server->drm_fd, req, flags,
				  nonblock ? (void *)(uintptr_t)token : NULL);
	drmModeAtomicFree(req);

	if (ret < 0) {
		DISP_ERR("Atomic commit failed for CRTC %u: %s\n",
			ctx->crtc_id, strerror(errno));
		return ret;
	}

	if (nonblock)
		cs->inflight_submit_us = _now_us();

	/*
	 * prev_configs drives dropped-plane blanking on the next frame.
	 * With one in-flight commit, no new plan is built before the flip.
	 */
	if (!test_only)
		mpp_disp_planner_commit(planner);

	*wait_flip = nonblock;

	DISP_DBG("CRTC %u commit: layers=%d, groups=%d\n",
		ctx->crtc_id, ctx->out.num_layers, ctx->nr_active);

	return 0;
}

/*
 * _finalize_commit - Complete one client/CRTC commit
 *
 * Writes result/ack_seq into the CRTC's SHM slot, then notifies the
 * client (COMMIT_RESPONSE for sync, notify_fd for async) and releases
 * that CRTC's back-pressure eventfd.
 */
static void _finalize_commit(struct mpp_disp_server *server,
			     struct mpp_disp_client *client, int crtc_index)
{
	struct client_crtc_commit *cc = &client->commits[crtc_index];
	struct mpp_disp_shm_slot *slot = NULL;
	uint64_t one = 1;

	cc->pending_crtcs--;
	if (cc->pending_crtcs != 0)
		return;

	if (client->shm_header && crtc_index >= 0 &&
	    crtc_index < (int)client->shm_header->num_slots)
		slot = &client->shm_header->slots[crtc_index];

	if (slot) {
		__atomic_store_n(&slot->result, cc->result, __ATOMIC_RELAXED);
		__atomic_store_n(&slot->ack_seq, cc->seq_num, __ATOMIC_RELEASE);
	}
	__atomic_thread_fence(__ATOMIC_SEQ_CST);

	if (cc->mode_sync) {
		mpp_disp_server_send_commit_response(client->sock_fd,
						     cc->seq_num, cc->result);
	} else if (cc->notify_fd >= 0) {
		if (write(cc->notify_fd, &one, sizeof(one)) < 0)
			DISP_WARN("Failed to signal eventfd: %s\n",
				  strerror(errno));
		close(cc->notify_fd);
		cc->notify_fd = -1;
	}

	if (client->event_fds[crtc_index] >= 0)
		write(client->event_fds[crtc_index], &one, sizeof(one));

	memset(cc, 0, sizeof(*cc));
	cc->notify_fd = -1;
}

/*
 * _promote_inflight - Freeze this frame's batch.
 * Doorbells arriving before the flip stay in the pending list.
 */
static void _promote_inflight(struct mpp_disp_crtc_state *cs)
{
	memcpy(cs->inflight_client_ids, cs->pending_client_ids,
	       (size_t)cs->num_pending * sizeof(cs->inflight_client_ids[0]));
	cs->num_inflight = cs->num_pending;
	cs->num_pending = 0;
}

/*
 * _finalize_inflight - Update completion state and notify clients
 *
 * Each in-flight client has its own per-CRTC commit state; completion of
 * one CRTC never waits for another.
 */
static void _finalize_inflight(struct mpp_disp_server *server,
			       int crtc_index, int result)
{
	struct mpp_disp_crtc_state *cs = &server->crtcs[crtc_index];

	for (int i = 0; i < cs->num_inflight; i++) {
		struct mpp_disp_client *client;
		struct client_crtc_commit *cc;

		client = mpp_disp_client_mgr_get(server->client_mgr,
						cs->inflight_client_ids[i]);
		if (!client)
			continue;

		cc = &client->commits[crtc_index];
		if (!cc->in_flight)
			continue;

		if (cc->result >= 0 && result < 0)
			cc->result = result;

		_finalize_commit(server, client, crtc_index);
	}

	cs->num_inflight = 0;
	cs->inflight_token = 0;
}

void mpp_disp_server_batch_enqueue(struct mpp_disp_server *server,
				   struct mpp_disp_client *client,
				   int crtc_index, uint32_t seq_num,
				   uint16_t flags, bool mode_sync,
				   int notify_fd)
{
	struct mpp_disp_crtc_state *cs;
	struct client_crtc_commit *cc;

	if (!server || !client || crtc_index < 0 ||
	    crtc_index >= server->num_crtcs)
		return;

	cs = &server->crtcs[crtc_index];
	cc = &client->commits[crtc_index];

	memset(cc, 0, sizeof(*cc));
	cc->in_flight = true;
	cc->pending_crtcs = 1;
	cc->seq_num = seq_num;
	cc->flags = flags;
	cc->mode_sync = mode_sync;
	cc->notify_fd = notify_fd;
	cc->result = 0;

	if (cs->num_pending >= MPP_DISP_MAX_COMMITS) {
		DISP_ERR("CRTC %d commit queue full\n", crtc_index);
		cc->result = -EBUSY;
		_finalize_commit(server, client, crtc_index);
		return;
	}

	cs->pending_client_ids[cs->num_pending++] = client->client_id;
}

int mpp_disp_server_batch_process_crtc(struct mpp_disp_server *server, int crtc_index)
{
	struct mpp_disp_crtc_state *cs = &server->crtcs[crtc_index];
	uint64_t now = _now_us();
	bool wait_flip = false;
	int result;

	/* A flip arriving after this line event is late, not lost, unless the
	 * grace period has expired. */
	if (cs->num_inflight > 0) {
		uint64_t age_us = now - cs->inflight_submit_us;

		if (age_us < (uint64_t)MPP_DISP_FLIP_GRACE_MS * 1000) {
			DISP_WARN("CRTC %d flip late (%llu us), deferring\n",
				  crtc_index, (unsigned long long)age_us);
			return 0;
		}

		DISP_ERR("CRTC %d flip event missing\n", crtc_index);
		_finalize_inflight(server, crtc_index, -EPROTO);
	}

	if (cs->num_pending == 0)
		return 0;

	_promote_inflight(cs);

	_collect_layers_for_crtc(server, crtc_index);

	result = _commit_single_crtc(server, crtc_index, &wait_flip);
	if (result < 0 || !wait_flip)
		_finalize_inflight(server, crtc_index, result);

	return result;
}

void mpp_disp_server_batch_flip_complete(struct mpp_disp_server *server,
					 int crtc_index, uint32_t token)
{
	struct mpp_disp_crtc_state *cs;

	if (!server || crtc_index < 0 || crtc_index >= server->num_crtcs)
		return;

	cs = &server->crtcs[crtc_index];
	if (cs->num_inflight == 0 || token != cs->inflight_token) {
		DISP_WARN("CRTC %d stale flip: token=%u, want=%u\n",
			  crtc_index, token, cs->inflight_token);
		return;
	}

	_finalize_inflight(server, crtc_index, 0);
}

void mpp_disp_server_batch_dispatch(struct mpp_disp_server *server)
{
	char buf[256];
	ssize_t n;

	/* drm_read() may return several whole events in one call. */
	while ((n = read(server->drm_fd, buf, sizeof(buf))) > 0) {
		ssize_t off = 0;

		while (off + (ssize_t)sizeof(struct drm_event) <= n) {
			struct drm_event *base = (struct drm_event *)(buf + off);
			int idx;

			if (base->length < sizeof(*base) ||
			    off + (ssize_t)base->length > n)
				break;

			if (base->type == DRM_ARTINCHIP_LINE_EVENT) {
				struct drm_artinchip_line_event *le;

				le = (struct drm_artinchip_line_event *)base;
				idx = mpp_disp_find_crtc_index(server,
							       le->crtc_id);
				if (idx >= 0) {
					mpp_disp_server_batch_process_crtc(
						server, idx);
					mpp_disp_server_batch_arm(server, idx);
				}
			} else if (base->type == DRM_EVENT_FLIP_COMPLETE) {
				struct drm_event_vblank *fe;

				fe = (struct drm_event_vblank *)base;
				idx = mpp_disp_find_crtc_index(server,
							       fe->crtc_id);
				if (idx >= 0)
					mpp_disp_server_batch_flip_complete(
						server, idx,
						(uint32_t)fe->user_data);
			}

			off += base->length;
		}
	}
}

void mpp_disp_server_batch_arm(struct mpp_disp_server *server, int crtc_index)
{
	struct drm_artinchip_wait_line arg = {
		.crtc_id = server->drm_mode_res->crtcs[crtc_index],
	};

	if (drmIoctl(server->drm_fd, DRM_IOCTL_ARTINCHIP_WAIT_LINE_EVENT, &arg) < 0)
		DISP_WARN("WAIT_LINE arm failed for CRTC %d, fallback to poll\n",
			 crtc_index);
}

int mpp_disp_server_batch_init(struct mpp_disp_server *server)
{
	if (!server)
		return -EINVAL;

	return 0;
}

void mpp_disp_server_batch_cleanup(struct mpp_disp_server *server)
{
	if (!server)
		return;

	for (int c = 0; c < server->num_crtcs; c++) {
		struct mpp_disp_crtc_state *cs = &server->crtcs[c];

		if (cs->num_inflight > 0)
			_finalize_inflight(server, c, -ESHUTDOWN);

		if (cs->num_pending > 0) {
			_promote_inflight(cs);
			_finalize_inflight(server, c, -ESHUTDOWN);
		}
	}
}
