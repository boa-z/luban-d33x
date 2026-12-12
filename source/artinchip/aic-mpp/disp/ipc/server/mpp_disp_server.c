/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <sys/mman.h>
#include <sys/eventfd.h>
#include <sys/stat.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <drm/drm_fourcc.h>

#include "mpp_disp_internal.h"
#include "mpp_disp_server.h"
#include "mpp_disp_server_socket.h"
#include "mpp_disp_client_mgr.h"
#include "mpp_disp_server_batch.h"
#include "../mpp_disp_protocol.h"
#include "../mpp_disp_transport.h"
#include "../../planner/mpp_disp_planner.h"
#include "../../util/format.h"

/**
 * DOC: overview
 *
 * MPP Display - IPC Server Main Implementation
 *
 * Main server loop with epoll event handling.
 */

static int _epoll_add_fd(int epoll_fd, int fd, uint32_t events)
{
	struct epoll_event ev;

	memset(&ev, 0, sizeof(ev));
	ev.events = events;
	ev.data.fd = fd;

	if (epoll_ctl(epoll_fd, EPOLL_CTL_ADD, fd, &ev) < 0) {
		DISP_ERR("epoll_ctl ADD failed: %s\n", strerror(errno));
		return -errno;
	}

	return 0;
}

static void _epoll_remove_fd(int epoll_fd, int fd)
{
	epoll_ctl(epoll_fd, EPOLL_CTL_DEL, fd, NULL);
}

/*
 * Client SHM cleanup
 */
static void _cleanup_client_shm(struct mpp_disp_client *client)
{
	size_t sz = sizeof(struct mpp_disp_shm_header);

	if (client->shm_header && client->shm_header != MAP_FAILED) {
		munmap(client->shm_header, sz);
		client->shm_header = NULL;
	}
	if (client->shm_fd >= 0) {
		close(client->shm_fd);
		client->shm_fd = -1;
	}
	if (client->shm_name[0])
		shm_unlink(client->shm_name);
}


/*
 * Client disconnect helpers
 */
static void _disable_client_planes(struct mpp_disp_server *server,
				    struct mpp_disp_client *client)
{
	uint32_t client_id = client->client_id;

	if (client_id == 0)
		return;

	/* A client may drive several displays, so sweep every CRTC */
	for (int c = 0; c < server->num_crtcs; c++) {
		struct mpp_disp_crtc_state *cs = &server->crtcs[c];

		for (int i = 0; i < MPP_DISP_MAX_PLANES_PER_CRTC; i++) {
			if (cs->plane_fb_state[i].plane_id == 0)
				continue;
			if (cs->plane_fb_state[i].client_id != client_id)
				continue;

			uint32_t plane_id = cs->plane_fb_state[i].plane_id;
			const struct mpp_disp_plane_prop_cache *pc =
				_get_prop_cache(server, plane_id);

			if (!pc)
				continue;

			drmModeAtomicReq *req = drmModeAtomicAlloc();
			if (!req)
				continue;

			if (pc->crtc_id)
				drmModeAtomicAddProperty(req, plane_id, pc->crtc_id, 0);
			if (pc->fb_id)
				drmModeAtomicAddProperty(req, plane_id, pc->fb_id, 0);

			int ret = drmModeAtomicCommit(server->drm_fd, req,
						      DRM_MODE_ATOMIC_ALLOW_MODESET, NULL);
			if (ret < 0)
				DISP_ERR("Disable plane %u failed: %s\n",
					plane_id, strerror(errno));
			drmModeAtomicFree(req);

			cs->plane_fb_state[i].fb_id = 0;
			cs->plane_fb_state[i].gem_handle = 0;
			cs->plane_fb_state[i].client_id = 0;
		}
	}
}

static void _release_client_fbs(struct mpp_disp_server *server,
				 struct mpp_disp_client *client)
{
	util_fb_cache_destroy(server->drm_fd, &client->fb_cache);

	for (uint32_t o = 0; o < MPP_DISP_MAX_CRTCS; o++)
		memset(&client->outputs[o], 0, sizeof(struct client_output));
	client->configured_mask = 0;
}

static void _disconnect_client(struct mpp_disp_server *server,
				struct mpp_disp_client *client)
{
	uint32_t client_id = client->client_id;
	int sock_fd = client->sock_fd;

	DISP_INFO("Client disconnected: fd=%d, id=%u\n", sock_fd, client_id);

	_disable_client_planes(server, client);
	_release_client_fbs(server, client);

	/* Drop queued commits so a reused client slot cannot inherit them */
	if (client_id != 0) {
		for (int c = 0; c < server->num_crtcs; c++) {
			struct mpp_disp_crtc_state *cs = &server->crtcs[c];
			int j = 0;

			for (int i = 0; i < cs->num_pending; i++) {
				if (cs->pending_client_ids[i] != client_id)
					cs->pending_client_ids[j++] =
						cs->pending_client_ids[i];
			}
			cs->num_pending = j;

			/* Keep the in-flight barrier; 0 never resolves to a client. */
			for (int i = 0; i < cs->num_inflight; i++) {
				if (cs->inflight_client_ids[i] == client_id)
					cs->inflight_client_ids[i] = 0;
			}
		}
	}

	for (int i = 0; i < MPP_DISP_MAX_CRTCS; i++) {
		if (client->event_fds[i] >= 0) {
			close(client->event_fds[i]);
			client->event_fds[i] = -1;
		}
		if (client->commits[i].notify_fd >= 0) {
			close(client->commits[i].notify_fd);
			client->commits[i].notify_fd = -1;
		}
	}

	_cleanup_client_shm(client);
	_epoll_remove_fd(server->epoll_fd, sock_fd);
	mpp_disp_server_close_client(sock_fd);

	if (client_id != 0)
		mpp_disp_client_mgr_unregister(server->client_mgr, client_id);

	mpp_disp_client_mgr_release(server->client_mgr, client);
}

/*
 * Request handlers
 */
static void _handle_new_connections(struct mpp_disp_server *server)
{
	while (1) {
		int client_sock = mpp_disp_server_accept_client(server->sock_fd);

		if (client_sock < 0) {
			if (client_sock == -EAGAIN)
				break;
			DISP_ERR("Failed to accept connection: %d\n", client_sock);
			break;
		}

		struct mpp_disp_client *client = mpp_disp_client_mgr_acquire(
			server->client_mgr, client_sock);
		if (!client) {
			DISP_WARN("Maximum clients reached, rejecting connection\n");
			mpp_disp_server_close_client(client_sock);
			continue;
		}

		if (_epoll_add_fd(server->epoll_fd, client_sock, EPOLLIN) < 0) {
			mpp_disp_client_mgr_release(server->client_mgr, client);
			mpp_disp_server_close_client(client_sock);
			continue;
		}

		DISP_INFO("New client accepted: fd=%d, total=%d\n",
			client_sock, server->client_mgr->num_clients);
	}
}

static void _handle_register_request(struct mpp_disp_server *server,
				      struct mpp_disp_client *client,
				      int client_sock, uint32_t seq_num)
{
	struct mpp_disp_client_register_resp reg_resp;
	struct mpp_disp_msg_header resp_header;
	int ret;

	memset(&reg_resp, 0, sizeof(reg_resp));

	ret = mpp_disp_client_mgr_register(server->client_mgr, client);
	if (ret < 0) {
		DISP_ERR("Failed to register client: %d\n", ret);
		reg_resp.result = ret;
		goto send_response;
	}

	/* Create one back-pressure eventfd per CRTC (binary semaphore) */
	for (int i = 0; i < server->num_crtcs; i++) {
		client->event_fds[i] = eventfd(1, EFD_SEMAPHORE);
		if (client->event_fds[i] < 0) {
			DISP_ERR("Failed to create eventfd for client %u crtc %d: %s\n",
				 client->client_id, i, strerror(errno));
			reg_resp.result = -errno;
			for (int k = 0; k < i; k++) {
				close(client->event_fds[k]);
				client->event_fds[k] = -1;
			}
			goto send_response;
		}
	}
	for (int i = 0; i < MPP_DISP_MAX_CRTCS; i++)
		client->commits[i].notify_fd = -1;

	reg_resp.client_id = client->client_id;
	reg_resp.result = 0;

	/* Create per-client shared memory (single slot) */
	snprintf(reg_resp.shm_name, MPP_DISP_SHM_NAME_MAX,
		 "/mpp_disp_shm_%u", client->client_id);

	size_t sz = sizeof(struct mpp_disp_shm_header);
	int sfd = shm_open(reg_resp.shm_name, O_CREAT | O_RDWR, 0600);

	if (sfd >= 0) {
		ftruncate(sfd, sz);
		struct mpp_disp_shm_header *h = mmap(NULL, sz,
			PROT_READ | PROT_WRITE, MAP_SHARED, sfd, 0);
		if (h != MAP_FAILED) {
			memset(h, 0, sz);
			h->magic = MPP_DISP_SHM_MAGIC;
			h->client_id = client->client_id;
			h->num_slots = server->num_crtcs;
			munmap(h, sz);
		}
		client->shm_fd = sfd;
		client->shm_header = mmap(NULL, sz,
			PROT_READ | PROT_WRITE, MAP_SHARED, sfd, 0);
		strncpy(client->shm_name, reg_resp.shm_name,
			MPP_DISP_SHM_NAME_MAX - 1);
		client->shm_name[MPP_DISP_SHM_NAME_MAX - 1] = '\0';
	} else {
		reg_resp.result = -errno;
		reg_resp.shm_name[0] = '\0';
		for (int i = 0; i < MPP_DISP_MAX_CRTCS; i++) {
			if (client->event_fds[i] >= 0) {
				close(client->event_fds[i]);
				client->event_fds[i] = -1;
			}
		}
		mpp_disp_client_mgr_unregister(server->client_mgr,
					      client->client_id);
		DISP_ERR("shm_open failed for client %u: %s\n",
			client->client_id, strerror(errno));
	}

	/* Populate CRTC list from server's DRM resources */
	reg_resp.num_crtcs = server->num_crtcs;
	if (reg_resp.num_crtcs > MPP_DISP_MAX_CRTCS)
		reg_resp.num_crtcs = MPP_DISP_MAX_CRTCS;
	for (uint32_t i = 0; i < reg_resp.num_crtcs; i++) {
		reg_resp.crtc_ids[i] = server->drm_mode_res->crtcs[i];
		reg_resp.crtc_sizes[i] = server->crtc_sizes[i];
	}

	if (reg_resp.result >= 0)
		DISP_INFO("Client registered: id=%u, shm=%s\n",
			client->client_id, reg_resp.shm_name);

send_response:
	memset(&resp_header, 0, sizeof(resp_header));
	resp_header.magic = MPP_DISP_MSG_MAGIC;
	resp_header.type = MPP_DISP_MSG_CLIENT_REGISTER;
	resp_header.seq_num = seq_num;
	resp_header.payload_size = sizeof(reg_resp);

	int send_fds[MPP_DISP_MAX_CRTCS];
	int num_send_fds = 0;

	for (int i = 0; i < server->num_crtcs; i++) {
		if (client->event_fds[i] >= 0)
			send_fds[num_send_fds++] = client->event_fds[i];
	}

	ret = mpp_disp_transport_send(client_sock, &resp_header,
				    &reg_resp, sizeof(reg_resp),
				    send_fds, num_send_fds);
	if (ret < 0)
		DISP_ERR("Failed to send register response: %d\n", ret);
}

/*
 * _import_layer_fb - Import DMA-BUF FDs for one layer into per-client cache
 *
 * Validates FDs, computes per-plane strides from the format table,
 * and imports via util_fb_cache_import (find-or-create by dma-buf inode).
 * On cache hit the existing GEM handles and FB are reused.
 *
 * Returns: number of FDs consumed (plane count, or 0 if no buffer).
 */
static int _import_layer_fb(struct mpp_disp_server *server,
			      struct mpp_disp_client *client,
			      struct mpp_disp_layer *layer,
			      const struct mpp_disp_layer_state *st,
			      int *fds, int fd_offset, int num_fds,
			      struct util_fb_cache_entry **fb_entry)
{
	int planes;
	uint32_t strides[4] = {0};
	const struct util_format_info *fi;
	int fb_result;

	if (!st->buf_format || st->buf_width == 0 || st->buf_height == 0) {
		DISP_ERR("Invalid buffer dimensions\n");
		return 0;
	}

	planes = util_format_plane_count(st->buf_format);
	if (planes == 0 || fd_offset + planes > num_fds)
		return 0;

	for (int p = 0; p < planes; p++) {
		if (fds[fd_offset + p] < 0)
			return 0;
	}

	fi = util_format_lookup_drm(st->buf_format);
	if (fi) {
		for (int p = 0; p < planes; p++) {
			/* Prefer explicit stride from SHM, fall back to format table */
			if (st->buf_stride[p])
				strides[p] = st->buf_stride[p];
			else if (fi->bpp[p])
				strides[p] = st->buf_width * fi->bpp[p] / 8;
		}
	} else {
		for (int p = 0; p < planes; p++)
			strides[p] = st->buf_stride[p];
	}

	fb_result = util_fb_cache_import(
		server->drm_fd, &client->fb_cache,
		&fds[fd_offset], planes,
		st->buf_width, st->buf_height,
		st->buf_format,
		strides, fb_entry);

	if (fb_result > 0) {
		layer->fb_id = (uint32_t)fb_result;
		if (*fb_entry)
			layer->gem_handle = (*fb_entry)->gem_handle;
	}

	return planes;
}

/*
 * _sync_client_output - Copy one CRTC's SHM slot into persistent state
 *
 * Returns 0 on success, negative errno on protocol error.  All DMA-BUF
 * FDs are closed on return; GEM handles are held by the FB cache.
 */
static int _sync_client_output(struct mpp_disp_server *server,
			       struct mpp_disp_client *client,
			       int ci, uint32_t crtc_id,
			       int *fds, int num_fds)
{
	struct mpp_disp_shm_header *shm = client->shm_header;
	struct mpp_disp_shm_slot *slot;
	struct client_output *co;
	int fd_consumed = 0;
	uint32_t l;
	int ret = 0;

	if (!shm) {
		ret = -ENOTCONN;
		goto close_fds;
	}

	if (shm->magic != MPP_DISP_SHM_MAGIC) {
		DISP_ERR("Invalid SHM magic\n");
		ret = -EPROTO;
		goto close_fds;
	}

	if (ci < 0 || ci >= MPP_DISP_MAX_CRTCS ||
	    (uint32_t)ci >= shm->num_slots) {
		ret = -EINVAL;
		goto close_fds;
	}

	slot = &shm->slots[ci];
	if (slot->crtc_id != crtc_id) {
		DISP_ERR("SHM slot %d crtc mismatch: slot=%u, header=%u\n",
			 ci, slot->crtc_id, crtc_id);
		ret = -EINVAL;
		goto close_fds;
	}

	co = &client->outputs[ci];
	co->crtc_id = crtc_id;
	co->num_layers = 0;

	for (l = 0; l < slot->num_layers; l++) {
		const struct mpp_disp_layer_state *st = &slot->layers[l];
		struct mpp_disp_layer *layer;
		uint32_t idx;

		if (!(st->flags & MPP_DISP_STATE_FLAG_ENABLED))
			continue;
		if (co->num_layers >= MPP_DISP_MAX_LAYERS_PER_OUTPUT)
			break;

		idx = co->num_layers;
		layer = &co->layers[idx];
		layer->client_id = client->client_id;
		memcpy(&layer->pending, st, sizeof(*st));

		fd_consumed += _import_layer_fb(server, client, layer, st,
					      fds, fd_consumed, num_fds,
					      &co->fb_entries[idx]);

		co->layer_ptrs[idx] = layer;
		co->num_layers++;
	}

	client->configured_mask |= (1u << ci);

close_fds:
	for (int i = 0; i < num_fds; i++) {
		if (fds[i] >= 0)
			close(fds[i]);
	}

	return ret;
}

/**
 * mpp_disp_find_crtc_index - Map a DRM CRTC id to its index
 */
int mpp_disp_find_crtc_index(const struct mpp_disp_server *server, uint32_t crtc_id)
{
	if (!server->drm_mode_res)
		return -1;

	for (int i = 0; i < server->drm_mode_res->count_crtcs; i++) {
		if (server->drm_mode_res->crtcs[i] == crtc_id)
			return i;
	}
	return -1;
}

/*
 * _close_fds - Close an array of received file descriptors
 */
static void _close_fds(int *fds, int num_fds)
{
	for (int i = 0; i < num_fds; i++) {
		if (fds[i] >= 0)
			close(fds[i]);
	}
}

/*
 * _fail_doorbell - Complete a doorbell that cannot be queued
 *
 * Sync clients get a COMMIT_RESPONSE; async clients get their notify_fd
 * signaled and closed.  Async failures do not write result/ack_seq, so
 * the client detects them via ack_seq mismatch.
 */
static void _fail_doorbell(int client_sock, uint32_t seq_num, bool mode_sync,
			   int notify_fd, int32_t result)
{
	uint64_t one = 1;

	if (mode_sync) {
		mpp_disp_server_send_commit_response(client_sock, seq_num, result);
	} else if (notify_fd >= 0) {
		if (write(notify_fd, &one, sizeof(one)) < 0)
			DISP_WARN("Failed to signal async notify fd: %s\n",
				  strerror(errno));
		close(notify_fd);
	}
}

/*
 * _handle_commit_doorbell - Synchronous commit doorbell handler
 *
 * Receives COMMIT_REQUEST: sync one SHM slot + DMA-BUF FDs, enqueues for
 * VSYNC, blocks the client until COMMIT_RESPONSE is sent.
 */
static void _handle_commit_doorbell(struct mpp_disp_server *server,
				     struct mpp_disp_client *client,
				     int client_sock,
				     uint32_t seq_num,
				     uint32_t crtc_id,
				     int *recv_fds, int num_fds,
				     uint16_t flags)
{
	uint32_t cid = client->client_id;
	int ci;

	DISP_DBG("Received commit doorbell: client=%u, seq=%u, crtc=%u, fds=%d\n",
	       cid, seq_num, crtc_id, num_fds);

	if (cid == 0) {
		DISP_WARN("Unregistered client attempted commit: fd=%d\n",
			 client_sock);
		_close_fds(recv_fds, num_fds);
		return;
	}

	ci = mpp_disp_find_crtc_index(server, crtc_id);
	if (ci < 0) {
		DISP_ERR("Commit for unknown CRTC %u (client %u, seq %u)\n",
			 crtc_id, cid, seq_num);
		_close_fds(recv_fds, num_fds);
		mpp_disp_server_send_commit_response(client_sock, seq_num, -EINVAL);
		return;
	}

	if (client->commits[ci].in_flight) {
		DISP_ERR("CRTC %d already has an in-flight commit (client %u)\n",
			 ci, cid);
		_close_fds(recv_fds, num_fds);
		mpp_disp_server_send_commit_response(client_sock, seq_num, -EBUSY);
		return;
	}

	if (_sync_client_output(server, client, ci, crtc_id,
				recv_fds, num_fds) < 0) {
		mpp_disp_server_send_commit_response(client_sock, seq_num, -EPROTO);
		return;
	}

	mpp_disp_server_batch_enqueue(server, client, ci, seq_num, flags,
				      true, -1);
}

/*
 * _handle_commit_async_doorbell - Asynchronous commit doorbell handler
 *
 * Receives COMMIT_ASYNC_REQUEST: sync one SHM slot + DMA-BUF FDs +
 * notify_fd (last fd).  The server signals notify_fd when that CRTC's
 * commit completes.  No COMMIT_RESPONSE is sent for async.
 */
static void _handle_commit_async_doorbell(struct mpp_disp_server *server,
					  struct mpp_disp_client *client,
					  int client_sock,
					  uint32_t seq_num,
					  uint32_t crtc_id,
					  int *recv_fds, int num_fds,
					  uint16_t flags)
{
	uint32_t cid = client->client_id;
	int notify_fd;
	int dma_fds_count;
	int ci;

	DISP_DBG("Received async doorbell: client=%u, seq=%u, crtc=%u, fds=%d\n",
	       cid, seq_num, crtc_id, num_fds);

	if (cid == 0) {
		DISP_WARN("Unregistered client async commit: fd=%d\n",
			 client_sock);
		_close_fds(recv_fds, num_fds);
		return;
	}

	if (num_fds < 1) {
		DISP_ERR("Async doorbell missing notify_fd: client=%u\n", cid);
		_close_fds(recv_fds, num_fds);
		return;
	}

	/*
	 * Last fd is the notify_fd (client-created eventfd).
	 * All preceding fds are DMA-BUF plane fds.
	 */
	notify_fd = recv_fds[num_fds - 1];
	dma_fds_count = num_fds - 1;

	ci = mpp_disp_find_crtc_index(server, crtc_id);
	if (ci < 0) {
		DISP_ERR("Async commit for unknown CRTC %u (client %u, seq %u)\n",
			 crtc_id, cid, seq_num);
		_close_fds(recv_fds, dma_fds_count);
		_fail_doorbell(client_sock, seq_num, false, notify_fd, -EINVAL);
		return;
	}

	if (client->commits[ci].in_flight) {
		DISP_ERR("CRTC %d already has an in-flight async commit (client %u)\n",
			 ci, cid);
		_close_fds(recv_fds, dma_fds_count);
		_fail_doorbell(client_sock, seq_num, false, notify_fd, -EBUSY);
		return;
	}

	/* Close any stale eventfd from a previous async commit on this CRTC */
	if (client->commits[ci].notify_fd >= 0) {
		close(client->commits[ci].notify_fd);
		client->commits[ci].notify_fd = -1;
	}

	if (_sync_client_output(server, client, ci, crtc_id,
				recv_fds, dma_fds_count) < 0) {
		_fail_doorbell(client_sock, seq_num, false, notify_fd, -EPROTO);
		return;
	}

	mpp_disp_server_batch_enqueue(server, client, ci, seq_num, flags,
				      false, notify_fd);
}

static void _handle_buf_add(struct mpp_disp_server *server,
			     struct mpp_disp_client *client,
			     int *recv_fds, int num_fds)
{
	struct mpp_disp_shm_header *shm = client->shm_header;
	uint32_t rd = shm->buf_req_rd;
	uint32_t slot = rd % MPP_DISP_MAX_BUF_REQS;
	uint32_t strides[4];
	int fb_result;
	struct util_fb_cache_entry *entry;
	int i;

	for (i = 0; i < shm->buf_reqs[slot].num_planes && i < 4; i++)
		strides[i] = shm->buf_reqs[slot].stride[i];

	fb_result = util_fb_cache_import(
		server->drm_fd, &client->fb_cache,
		recv_fds, (int)shm->buf_reqs[slot].num_planes,
		(int)shm->buf_reqs[slot].width,
		(int)shm->buf_reqs[slot].height,
		shm->buf_reqs[slot].format,
		strides, &entry);

	if (fb_result <= 0)
		DISP_ERR("BUF_ADD import failed: slot=%u, fb_result=%d\n",
			slot, fb_result);

	for (i = 0; i < num_fds; i++)
		close(recv_fds[i]);

	shm->buf_req_rd = rd + 1;
}

static void _handle_buf_remove(struct mpp_disp_server *server,
				struct mpp_disp_client *client,
				int *recv_fds, int num_fds)
{
	struct mpp_disp_shm_header *shm = client->shm_header;
	uint32_t rd = shm->buf_req_rd;
	uint32_t slot = rd % MPP_DISP_MAX_BUF_REQS;
	struct stat st;
	ino_t ino = 0;

	if (num_fds > 0 && fstat(recv_fds[0], &st) == 0)
		ino = st.st_ino;

	if (ino != 0) {
		int ret = util_fb_cache_remove_by_ino(
			server->drm_fd, &client->fb_cache, ino,
			shm->buf_reqs[slot].width,
			shm->buf_reqs[slot].height,
			shm->buf_reqs[slot].format);
		if (ret < 0 && ret != -ENOENT)
			DISP_ERR("BUF_REMOVE failed: slot=%u, ret=%d\n",
				slot, ret);
	}

	for (int i = 0; i < num_fds; i++)
		close(recv_fds[i]);

	shm->buf_req_rd = rd + 1;
}

static void _handle_unregister_request(struct mpp_disp_server *server,
					struct mpp_disp_client *client)
{
	_disconnect_client(server, client);
}

static void _handle_client_request(struct mpp_disp_server *server, int client_sock)
{
	struct mpp_disp_msg_header header;
	int recv_fds_tmp[MPP_DISP_MAX_LAYERS_PER_OUTPUT * 4 + 1];
	int num_fds_tmp = 0;
	struct mpp_disp_client *client;
	int ret;

	client = mpp_disp_client_mgr_find_by_fd(server->client_mgr, client_sock);
	if (!client) {
		DISP_WARN("Unknown client fd: %d\n", client_sock);
		return;
	}

	ret = mpp_disp_transport_recv_timeout(client_sock, &header,
					      &header, 0,
					      recv_fds_tmp,
				      MPP_DISP_MAX_LAYERS_PER_OUTPUT * 4 + 1,
				      &num_fds_tmp,
					      -1);
	if (ret < 0) {
		if (ret == -ECONNRESET)
			_disconnect_client(server, client);
		else
			DISP_ERR("Failed to receive message: %d\n", ret);
		return;
	}

	switch (header.type) {
	case MPP_DISP_MSG_CLIENT_REGISTER:
		_handle_register_request(server, client, client_sock,
					 header.seq_num);
		break;
	case MPP_DISP_MSG_COMMIT_REQUEST:
		_handle_commit_doorbell(server, client, client_sock,
					header.seq_num, header.crtc_id,
					recv_fds_tmp, num_fds_tmp,
					header.flags);
		break;
	case MPP_DISP_MSG_COMMIT_ASYNC_REQUEST:
		_handle_commit_async_doorbell(server, client, client_sock,
						header.seq_num, header.crtc_id,
						recv_fds_tmp,
						num_fds_tmp, header.flags);
		break;
	case MPP_DISP_MSG_CLIENT_UNREGISTER:
		_handle_unregister_request(server, client);
		break;
	case MPP_DISP_MSG_MPP_BUF_ADD:
		_handle_buf_add(server, client, recv_fds_tmp, num_fds_tmp);
		break;
	case MPP_DISP_MSG_MPP_BUF_REMOVE:
		_handle_buf_remove(server, client, recv_fds_tmp, num_fds_tmp);
		break;
	default:
		DISP_WARN("Unknown message type: %u\n", header.type);
		break;
	}
}

/*
 * DRM Resources & Property Cache
 */
struct prop_name_map {
	const char *name;
	size_t offset;
};

static const struct prop_name_map _prop_map[] = {
	{ "CRTC_ID", offsetof(struct mpp_disp_plane_prop_cache, crtc_id) },
	{ "FB_ID",   offsetof(struct mpp_disp_plane_prop_cache, fb_id) },
	{ "CRTC_X",  offsetof(struct mpp_disp_plane_prop_cache, crtc_x) },
	{ "CRTC_Y",  offsetof(struct mpp_disp_plane_prop_cache, crtc_y) },
	{ "CRTC_W",  offsetof(struct mpp_disp_plane_prop_cache, crtc_w) },
	{ "CRTC_H",  offsetof(struct mpp_disp_plane_prop_cache, crtc_h) },
	{ "SRC_X",   offsetof(struct mpp_disp_plane_prop_cache, src_x) },
	{ "SRC_Y",   offsetof(struct mpp_disp_plane_prop_cache, src_y) },
	{ "SRC_W",   offsetof(struct mpp_disp_plane_prop_cache, src_w) },
	{ "SRC_H",   offsetof(struct mpp_disp_plane_prop_cache, src_h) },
	{ "zpos",    offsetof(struct mpp_disp_plane_prop_cache, zpos) },
	{ "rect_zpos",  offsetof(struct mpp_disp_plane_prop_cache, rect_zpos) },
	{ "alpha_en",       offsetof(struct mpp_disp_plane_prop_cache, alpha_en) },
	{ "alpha_mode",     offsetof(struct mpp_disp_plane_prop_cache, alpha_mode) },
	{ "global_alpha",   offsetof(struct mpp_disp_plane_prop_cache, global_alpha) },
	{ "pixel blend mode", offsetof(struct mpp_disp_plane_prop_cache, blend_mode) },
};

static void _free_plane_res(struct mpp_disp_server *server)
{
	int i;

	if (!server->plane_res)
		return;

	for (i = 0; i < server->num_planes; i++) {
		if (server->plane_res[i])
			drmModeFreePlane(server->plane_res[i]);
	}
	free(server->plane_res);
	server->plane_res = NULL;
}

static int _build_drm_cache(struct mpp_disp_server *server)
{
	int i, j;

	server->drm_mode_res = drmModeGetResources(server->drm_fd);
	if (!server->drm_mode_res)
		return -errno;

	server->drm_plane_res = drmModeGetPlaneResources(server->drm_fd);
	if (!server->drm_plane_res) {
		drmModeFreeResources(server->drm_mode_res);
		server->drm_mode_res = NULL;
		return -errno;
	}

	server->num_planes = server->drm_plane_res->count_planes;
	server->plane_info = calloc(server->num_planes,
				       sizeof(struct mpp_disp_plane_info));
	server->prop_cache = calloc(server->num_planes,
				    sizeof(struct mpp_disp_plane_prop_cache));
	server->prop_cache_count = server->num_planes;

	server->plane_res = calloc(server->num_planes, sizeof(drmModePlane *));

	if (!server->plane_info || !server->prop_cache || !server->plane_res) {
		DISP_ERR("Failed to allocate DRM resource arrays\n");
		free(server->plane_info);
		free(server->prop_cache);
		server->plane_info = NULL;
		server->prop_cache = NULL;
		_free_plane_res(server);
		drmModeFreePlaneResources(server->drm_plane_res);
		server->drm_plane_res = NULL;
		drmModeFreeResources(server->drm_mode_res);
		server->drm_mode_res = NULL;
		return -ENOMEM;
	}

	for (i = 0; i < server->num_planes; i++) {
		uint32_t plane_id = server->drm_plane_res->planes[i];
		drmModePlanePtr plane = drmModeGetPlane(server->drm_fd, plane_id);
		drmModeObjectProperties *props;

		server->plane_info[i].plane_id = plane_id;
		server->prop_cache[i].plane_id = plane_id;

		if (plane) {
			server->plane_info[i].possible_crtcs = plane->possible_crtcs;
			server->plane_info[i].formats = plane->formats;
			server->plane_info[i].nr_formats = plane->count_formats;
			server->plane_res[i] = plane;
		}

		props = drmModeObjectGetProperties(server->drm_fd, plane_id,
						   DRM_MODE_OBJECT_PLANE);
		if (!props)
			continue;

		for (j = 0; j < props->count_props; j++) {
			drmModePropertyPtr p = drmModeGetProperty(
				server->drm_fd, props->props[j]);
			if (!p)
				continue;

			for (size_t k = 0; k < ARRAY_SIZE(_prop_map); k++) {
				if (strncmp(p->name, _prop_map[k].name,
					    DRM_PROP_NAME_LEN) == 0) {
					uint32_t *field = (uint32_t *)(
						(char *)&server->prop_cache[i] +
						_prop_map[k].offset);
					*field = p->prop_id;
					break;
				}
			}

			if (strncmp(p->name, "layer_id", DRM_PROP_NAME_LEN) == 0)
				server->plane_info[i].layer_id =
					(uint8_t)props->prop_values[j];
			else if (strncmp(p->name, "rect_zpos",
					 DRM_PROP_NAME_LEN) == 0)
				server->plane_info[i].rect_zpos =
					(int8_t)props->prop_values[j];
			else if (strncmp(p->name, "type", DRM_PROP_NAME_LEN) == 0)
				server->plane_info[i].is_primary =
					props->prop_values[j] == DRM_PLANE_TYPE_PRIMARY;

			drmModeFreeProperty(p);
		}
		drmModeFreeObjectProperties(props);
	}

	DISP_INFO("DRM resources built: %d planes\n", server->num_planes);
	return 0;
}

static void _destroy_drm_cache(struct mpp_disp_server *server)
{
	free(server->prop_cache);
	server->prop_cache = NULL;
	server->prop_cache_count = 0;

	free(server->plane_info);
	server->plane_info = NULL;

	_free_plane_res(server);

	if (server->drm_plane_res) {
		drmModeFreePlaneResources(server->drm_plane_res);
		server->drm_plane_res = NULL;
	}

	if (server->drm_mode_res) {
		drmModeFreeResources(server->drm_mode_res);
		server->drm_mode_res = NULL;
	}
}

/*
 * Server lifecycle
 */
int mpp_disp_server_init(struct mpp_disp_server *server,
			const char *socket_path,
			const char *drm_node)
{
	int ret = 0;
	const char *node;

	if (!server || !socket_path)
		return -EINVAL;

	memset(server, 0, sizeof(*server));
	server->drm_fd = -1;
	server->sock_fd = -1;
	server->epoll_fd = -1;

	/* Resolve DRM device: CLI arg > default */
	node = drm_node ? drm_node : MPP_DISP_DEFAULT_DRM_NODE;

	/* Open DRM device */
	server->drm_fd = open(node, O_RDWR | O_CLOEXEC);
	if (server->drm_fd < 0) {
		ret = -errno;
		DISP_ERR("Failed to open DRM device '%s': %s\n",
			node, strerror(errno));
		goto err;
	}

	/* Enable atomic KMS */
	ret = drmSetClientCap(server->drm_fd, DRM_CLIENT_CAP_ATOMIC, 1);
	if (ret < 0) {
		ret = -ENOTSUP;
		DISP_ERR("Atomic KMS not supported\n");
		goto err;
	}

	/* Build DRM resource cache */
	ret = _build_drm_cache(server);
	if (ret < 0) {
		DISP_ERR("Failed to build DRM resources: %d\n", ret);
		goto err;
	}

	/* Create client manager */
	server->client_mgr = mpp_disp_client_mgr_create();
	if (!server->client_mgr) {
		ret = -ENOMEM;
		goto err;
	}

	/* Create Unix socket */
	server->sock_fd = mpp_disp_server_create_socket(socket_path);
	if (server->sock_fd < 0) {
		ret = server->sock_fd;
		goto err;
	}

	/* Setup epoll */
	server->epoll_fd = epoll_create1(0);
	if (server->epoll_fd < 0) {
		ret = -errno;
		DISP_ERR("epoll_create1 failed: %s\n", strerror(errno));
		goto err;
	}

	ret = _epoll_add_fd(server->epoll_fd, server->sock_fd, EPOLLIN);
	if (ret < 0)
		goto err;

	/* Create planners (one per CRTC) */
	int nr_crtcs = server->drm_mode_res->count_crtcs;

	if (nr_crtcs > MPP_DISP_MAX_CRTCS)
		nr_crtcs = MPP_DISP_MAX_CRTCS;
	server->num_crtcs = nr_crtcs;

	ret = mpp_disp_probe_crtc_sizes(server->drm_fd, server->drm_mode_res,
					server->crtc_sizes, server->num_crtcs);
	if (ret < 0)
		DISP_WARN("Failed to probe CRTC sizes: %d\n", ret);

	for (int i = 0; i < nr_crtcs; i++) {
		struct mpp_disp_crtc_state *cs = &server->crtcs[i];

		cs->crtc_index = i;

		server->planners[i] = mpp_disp_planner_create(
			server->plane_info, server->num_planes, i);
		if (!server->planners[i])
			DISP_WARN("Failed to create planner for CRTC %d (crtc_id=%u)\n",
				i, server->drm_mode_res->crtcs[i]);

		/* Bind persistent layer pointer array and max_layers once */
		cs->commit_ctx.out.layers     = cs->commit_ctx.layer_ptrs;
		cs->commit_ctx.out.max_layers = MPP_DISP_MAX_MERGED_LAYERS;
	}

	/* Non-blocking DRM fd for future PAGE_FLIP / LINE_IRQ events */
	fcntl(server->drm_fd, F_SETFL, O_NONBLOCK);
	ret = _epoll_add_fd(server->epoll_fd, server->drm_fd, EPOLLIN);
	if (ret < 0)
		goto err;

	/* Initialize VSYNC processor */
	ret = mpp_disp_server_batch_init(server);
	if (ret < 0)
		goto err;

	server->running = true;

	DISP_INFO("Server initialized: socket=%s, drm_fd=%d, planes=%d, crtcs=%d, epoll_fd=%d\n",
		socket_path, server->drm_fd, server->num_planes,
		server->num_crtcs, server->epoll_fd);

	return 0;

err:
	mpp_disp_server_cleanup(server, socket_path);
	return ret;
}

void mpp_disp_server_cleanup(struct mpp_disp_server *server,
			    const char *socket_path)
{
	if (!server)
		return;

	/* Cleanup VSYNC processor */
	mpp_disp_server_batch_cleanup(server);

	/* Destroy planners */
	for (int i = 0; i < server->num_crtcs; i++) {
		if (server->planners[i]) {
			mpp_disp_planner_destroy(server->planners[i]);
			server->planners[i] = NULL;
		}
	}

	/* Close all client connections */
	if (server->client_mgr) {
		for (int i = 0; i < MPP_DISP_CLIENT_MGR_MAX_CLIENTS; i++) {
			struct mpp_disp_client *c = &server->client_mgr->clients[i];

			if (c->active) {
				util_fb_cache_destroy(server->drm_fd,
						      &c->fb_cache);
				_cleanup_client_shm(c);
				for (int k = 0; k < MPP_DISP_MAX_CRTCS; k++) {
					if (c->event_fds[k] >= 0) {
						close(c->event_fds[k]);
						c->event_fds[k] = -1;
					}
					if (c->commits[k].notify_fd >= 0) {
						close(c->commits[k].notify_fd);
						c->commits[k].notify_fd = -1;
					}
				}
				_epoll_remove_fd(server->epoll_fd, c->sock_fd);
				mpp_disp_server_close_client(c->sock_fd);
				c->active = false;
			}
		}
	}

	/* Free DRM resources */
	_destroy_drm_cache(server);

	if (server->client_mgr) {
		mpp_disp_client_mgr_destroy(server->client_mgr);
		server->client_mgr = NULL;
	}

	if (server->epoll_fd >= 0) {
		close(server->epoll_fd);
		server->epoll_fd = -1;
	}

	if (server->sock_fd >= 0) {
		close(server->sock_fd);
		server->sock_fd = -1;
		if (socket_path)
			unlink(socket_path);
	}

	if (server->drm_fd >= 0) {
		close(server->drm_fd);
		server->drm_fd = -1;
	}

	DISP_DBG("Server cleaned up\n");
}

int mpp_disp_server_run(struct mpp_disp_server *server)
{
	struct epoll_event events[EPOLL_MAX_EVENTS];

	if (!server)
		return -EINVAL;

	/* Arm initial line events for all CRTCs */
	for (int c = 0; c < server->num_crtcs; c++)
		mpp_disp_server_batch_arm(server, c);

	DISP_INFO("Server starting main loop (event-driven)...\n");

	while (server->running) {
		int nfds;

		nfds = epoll_wait(server->epoll_fd, events, EPOLL_MAX_EVENTS, -1);

		if (nfds < 0) {
			if (errno == EINTR)
				continue;
			DISP_ERR("epoll_wait failed: %s\n", strerror(errno));
			break;
		}

		for (int i = 0; i < nfds; i++) {
			if (events[i].data.fd == server->sock_fd)
				_handle_new_connections(server);
			else if (events[i].data.fd == server->drm_fd)
				mpp_disp_server_batch_dispatch(server);
			else
				_handle_client_request(server,
						       events[i].data.fd);
		}
	}

	DISP_INFO("Server stopped\n");
	return 0;
}

void mpp_disp_server_stop(struct mpp_disp_server *server)
{
	if (server)
		server->running = false;
}
