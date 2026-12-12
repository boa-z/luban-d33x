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
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/mman.h>
#include <fcntl.h>

#include "mpp_disp_internal.h"
#include "mpp_disp_client.h"
#include "../mpp_disp_protocol.h"
#include "../mpp_disp_transport.h"

int mpp_disp_client_register(struct mpp_disp_device *dev)
{
	struct mpp_disp_msg_header header;
	struct mpp_disp_client_register_resp reg_resp;
	int recv_fds[MPP_DISP_MAX_CRTCS];
	int num_recv_fds = 0;
	int ret;

	if (!dev || dev->commit_mode != MPP_DISP_COMMIT_IPC) {
		DISP_ERR("Not in IPC mode or invalid device\n");
		return -EINVAL;
	}

	if (dev->ipc_sock < 0) {
		DISP_ERR("IPC socket not connected\n");
		return -ENOTCONN;
	}

	/* Send registration request (no payload) */
	memset(&header, 0, sizeof(header));
	header.magic = MPP_DISP_MSG_MAGIC;
	header.type = MPP_DISP_MSG_CLIENT_REGISTER;
	header.seq_num = 0;
	header.payload_size = 0;

	ret = mpp_disp_transport_send(dev->ipc_sock, &header,
				    NULL, 0, NULL, 0);
	if (ret < 0) {
		DISP_ERR("Failed to send registration request: %d\n", ret);
		return ret;
	}

	/* Receive registration response + eventfd via SCM_RIGHTS */
	ret = mpp_disp_transport_recv_timeout(dev->ipc_sock, &header,
					     &reg_resp, sizeof(reg_resp),
					     recv_fds, MPP_DISP_MAX_CRTCS,
					     &num_recv_fds,
					     MPP_DISP_REGISTER_TIMEOUT_MS);
	if (ret < 0) {
		DISP_ERR("Failed to receive registration response: %d\n", ret);
		return ret;
	}

	if (header.type != MPP_DISP_MSG_CLIENT_REGISTER) {
		DISP_ERR("Unexpected response type: %u\n", header.type);
		return -EPROTO;
	}

	if (reg_resp.result < 0) {
		DISP_ERR("Server rejected registration: %d\n", reg_resp.result);
		return reg_resp.result;
	}

	/* Populate CRTC list from server response */
	if (reg_resp.num_crtcs == 0 ||
	    reg_resp.num_crtcs > MPP_DISP_MAX_CRTCS) {
		DISP_ERR("Invalid CRTC count from server: %u\n", reg_resp.num_crtcs);
		for (int i = 0; i < num_recv_fds; i++)
			close(recv_fds[i]);
		return -EPROTO;
	}

	if (num_recv_fds != (int)reg_resp.num_crtcs) {
		DISP_ERR("Expected %u eventfds, received %d\n",
			 reg_resp.num_crtcs, num_recv_fds);
		for (int i = 0; i < num_recv_fds; i++)
			close(recv_fds[i]);
		return -EPROTO;
	}

	/* Store assigned client_id, per-CRTC eventfds, and init sequence */
	dev->client_id = reg_resp.client_id;
	for (int i = 0; i < num_recv_fds; i++)
		dev->commit_eventfds[i] = recv_fds[i];
	dev->seq_num = 1;

	dev->num_crtcs = reg_resp.num_crtcs;
	memcpy(dev->crtc_ids, reg_resp.crtc_ids,
	       reg_resp.num_crtcs * sizeof(uint32_t));
	memcpy(dev->crtc_sizes, reg_resp.crtc_sizes,
	       reg_resp.num_crtcs * sizeof(struct mpp_size));

	DISP_INFO("Registered: client_id=%u, crtcs=%u, shm=%s, eventfds=%d,%d\n",
		dev->client_id, dev->num_crtcs, reg_resp.shm_name,
		dev->commit_eventfds[0],
		dev->num_crtcs > 1 ? dev->commit_eventfds[1] : -1);

	/* Open and map shared memory (single slot) */
	dev->shm_fd = shm_open(reg_resp.shm_name, O_RDWR, 0600);
	if (dev->shm_fd < 0) {
		DISP_ERR("Failed to shm_open %s: %s\n",
		       reg_resp.shm_name, strerror(errno));
		for (int i = 0; i < dev->num_crtcs; i++) {
			close(dev->commit_eventfds[i]);
			dev->commit_eventfds[i] = -1;
		}
		return -errno;
	}

	size_t shm_size = sizeof(struct mpp_disp_shm_header);

	dev->shm_header = mmap(NULL, shm_size, PROT_READ | PROT_WRITE,
			       MAP_SHARED, dev->shm_fd, 0);
	if (dev->shm_header == MAP_FAILED) {
		DISP_ERR("Failed to mmap shm: %s\n", strerror(errno));
		close(dev->shm_fd);
		dev->shm_fd = -1;
		for (int i = 0; i < dev->num_crtcs; i++) {
			close(dev->commit_eventfds[i]);
			dev->commit_eventfds[i] = -1;
		}
		return -errno;
	}

	DISP_DBG("Shared memory mapped: size=%zu\n", shm_size);

	return 0;
}

void mpp_disp_client_unregister(struct mpp_disp_device *dev)
{
	struct mpp_disp_msg_header header;
	int ret;

	if (!dev || dev->client_id == 0)
		return;

	if (dev->ipc_sock < 0)
		return;

	DISP_INFO("Unregistering from server: client_id=%u\n", dev->client_id);

	/* Send unregister request */
	memset(&header, 0, sizeof(header));
	header.magic = MPP_DISP_MSG_MAGIC;
	header.type = MPP_DISP_MSG_CLIENT_UNREGISTER;
	header.seq_num = __atomic_add_fetch(&dev->seq_num, 1, __ATOMIC_RELAXED);
	header.payload_size = 0;

	ret = mpp_disp_transport_send(dev->ipc_sock, &header, NULL, 0, NULL, 0);
	if (ret < 0)
		DISP_WARN("Failed to send unregister request: %d\n", ret);

	/* Close per-CRTC back-pressure eventfds */
	for (int i = 0; i < MPP_DISP_MAX_CRTCS; i++) {
		if (dev->commit_eventfds[i] >= 0) {
			close(dev->commit_eventfds[i]);
			dev->commit_eventfds[i] = -1;
		}
	}

	/* Unmap shared memory */
	if (dev->shm_header && dev->shm_header != MAP_FAILED) {
		size_t shm_size = sizeof(struct mpp_disp_shm_header);
		munmap(dev->shm_header, shm_size);
		dev->shm_header = NULL;
	}

	if (dev->shm_fd >= 0) {
		close(dev->shm_fd);
		dev->shm_fd = -1;
	}

	/* Reset client state */
	dev->client_id = 0;
	dev->seq_num = 0;
}

