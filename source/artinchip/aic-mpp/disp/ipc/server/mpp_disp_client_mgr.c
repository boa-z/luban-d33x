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

#include "mpp_disp_internal.h"
#include "mpp_disp_client_mgr.h"

/**
 * DOC: overview
 *
 * MPP Display - Client Manager Implementation
 *
 * Manages connected clients: slot allocation, identity, and lookup.
 * DRM resource cleanup is handled by server-level per-plane FB state.
 */

struct mpp_disp_client_mgr *mpp_disp_client_mgr_create(void)
{
	struct mpp_disp_client_mgr *mgr;

	mgr = calloc(1, sizeof(*mgr));
	if (!mgr)
		DISP_ERR("Failed to allocate client manager\n");

	return mgr;
}

void mpp_disp_client_mgr_destroy(struct mpp_disp_client_mgr *mgr)
{
	if (!mgr)
		return;

	free(mgr);
}

struct mpp_disp_client *mpp_disp_client_mgr_acquire(struct mpp_disp_client_mgr *mgr,
						       int sock_fd)
{
	if (!mgr)
		return NULL;

	for (int i = 0; i < MPP_DISP_CLIENT_MGR_MAX_CLIENTS; i++) {
		if (!mgr->clients[i].active) {
			struct mpp_disp_client *c = &mgr->clients[i];

			memset(c, 0, sizeof(*c));
			mpp_list_init(&c->fb_cache);
			c->sock_fd = sock_fd;
			c->active = true;
			c->shm_fd = -1;
			for (int k = 0; k < MPP_DISP_MAX_CRTCS; k++) {
				c->event_fds[k] = -1;
				c->commits[k].notify_fd = -1;
			}
			mgr->num_clients++;

			DISP_DBG("Acquired client slot %d for fd=%d\n", i, sock_fd);
			return c;
		}
	}

	DISP_WARN("Client manager full (%d clients)\n", mgr->num_clients);
	return NULL;
}

void mpp_disp_client_mgr_release(struct mpp_disp_client_mgr *mgr,
				struct mpp_disp_client *client)
{
	if (!mgr || !client || !client->active)
		return;

	client->active = false;
	mgr->num_clients--;
}

int mpp_disp_client_mgr_register(struct mpp_disp_client_mgr *mgr,
				struct mpp_disp_client *client)
{
	if (!mgr || !client || !client->active)
		return -EINVAL;

	/* Assign client_id based on slot index */
	ptrdiff_t idx = client - mgr->clients;
	client->client_id = (uint32_t)(idx + 1);

	DISP_INFO("Client registered: client_id=%u\n", client->client_id);

	return 0;
}

void mpp_disp_client_mgr_unregister(struct mpp_disp_client_mgr *mgr,
				   uint32_t client_id)
{
	struct mpp_disp_client *client;

	if (!mgr || client_id == 0)
		return;

	client = mpp_disp_client_mgr_get(mgr, client_id);
	if (!client) {
		DISP_WARN("Client %u not found for unregister\n", client_id);
		return;
	}

	DISP_INFO("Client unregistered: client_id=%u\n", client_id);

	client->client_id = 0;
}

struct mpp_disp_client *mpp_disp_client_mgr_get(struct mpp_disp_client_mgr *mgr,
					     uint32_t client_id)
{
	int idx;

	if (!mgr || client_id == 0)
		return NULL;

	idx = (int)(client_id - 1);
	if (idx < 0 || idx >= MPP_DISP_CLIENT_MGR_MAX_CLIENTS)
		return NULL;

	if (!mgr->clients[idx].active || mgr->clients[idx].client_id != client_id)
		return NULL;

	return &mgr->clients[idx];
}

struct mpp_disp_client *mpp_disp_client_mgr_find_by_fd(struct mpp_disp_client_mgr *mgr,
						     int sock_fd)
{
	if (!mgr)
		return NULL;

	for (int i = 0; i < MPP_DISP_CLIENT_MGR_MAX_CLIENTS; i++) {
		if (mgr->clients[i].active && mgr->clients[i].sock_fd == sock_fd)
			return &mgr->clients[i];
	}

	return NULL;
}
