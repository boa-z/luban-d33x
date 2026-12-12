/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/eventfd.h>

#include "mpp_disp_internal.h"
#include "mpp_disp_commit.h"
#include "../ipc/mpp_disp_protocol.h"
#include "../ipc/mpp_disp_transport.h"
#include "../util/format.h"

/**
 * DOC: overview
 *
 * MPP Display - IPC Commit Executor
 *
 * Synchronous commit flow:
 * 1. Block on the CRTC's back-pressure eventfd (wait for that SHM slot)
 * 2. Write layer state for the output to its SHM slot
 * 3. Send UDS doorbell (crtc_id) + DMA-BUF FDs
 * 4. Block on recv(COMMIT_RESPONSE), discarding stale responses
 * 5. On success: promote pending -> committed for all layers
 * 6. Return commit result
 *
 * Asynchronous commit flow:
 * 1. Block on the CRTC's back-pressure eventfd
 * 2. Write layer state for the output to its SHM slot
 * 3. Create eventfd for async completion notification
 * 4. Send UDS doorbell (crtc_id) + DMA-BUF FDs + event_fd
 * 5. Return event_fd immediately (no blocking wait)
 * 6. On server completion (event_fd readable):
 *    read result/ack_seq from the SHM slot, then promote state on success
 */

/*
 * Flags accepted by the IPC synchronous commit.  TEST_ONLY lets a client
 * validate a plan (for example, whether a pinned hardware group exists and
 * accepts the layer) without touching the display.  Async commit keeps
 * ALLOW_MODESET only: it has no applied flip to report, and its completion
 * path promotes pending state unconditionally.
 */
#define IPC_SYNC_SUPPORTED_FLAGS \
	(DRM_MODE_ATOMIC_ALLOW_MODESET | DRM_MODE_ATOMIC_TEST_ONLY)

static int _ipc_executor_init(struct mpp_disp_device *dev, const char *config)
{
	const char *sock_path;
	struct sockaddr_un addr;
	int sock;
	int ret;

	if (!config) {
		DISP_ERR("Invalid config for IPC mode: NULL\n");
		return -EINVAL;
	}

	sock_path = config;

	DISP_INFO("Connecting to server at %s...\n", sock_path);

	sock = socket(AF_UNIX, SOCK_SEQPACKET, 0);
	if (sock < 0) {
		DISP_ERR("Failed to create socket: %s\n", strerror(errno));
		return -errno;
	}

	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	strncpy(addr.sun_path, sock_path, sizeof(addr.sun_path) - 1);

	ret = connect(sock, (struct sockaddr *)&addr, sizeof(addr));
	if (ret < 0) {
		DISP_ERR("Failed to connect to server: %s\n", strerror(errno));
		close(sock);
		return -errno;
	}

	dev->ipc_sock = sock;
	DISP_INFO("Connected to server: fd=%d\n", sock);

	return 0;
}

/*
 * _fill_shm - Copy pending state for an output to its SHM slot
 * @output: Output to commit
 * @shm:    Shared memory header
 * @seq:    Submission sequence number
 *
 * Return: 0 on success, negative errno on invalid slot.
 */
static int _fill_shm(struct mpp_disp_output *output,
		     struct mpp_disp_shm_header *shm, uint32_t seq)
{
	struct mpp_disp_shm_slot *slot;
	uint32_t layer_idx = 0;

	if (!shm || output->crtc_index < 0 ||
	    (uint32_t)output->crtc_index >= shm->num_slots) {
		DISP_ERR("Invalid SHM slot for crtc_index %d\n",
			 output->crtc_index);
		return -EINVAL;
	}

	slot = &shm->slots[output->crtc_index];
	slot->crtc_id = output->crtc_id;
	slot->req_seq = seq;
	slot->ack_seq = 0;
	slot->result = 0;

	for (int i = 0; i < output->num_layers; i++) {
		struct mpp_disp_layer *layer = output->layers[i];

		if (!layer || !mpp_disp_layer_is_enabled(layer))
			continue;

		memcpy(&slot->layers[layer_idx],
		       &layer->pending, sizeof(layer->pending));

		layer_idx++;
	}
	slot->num_layers = layer_idx;
	DISP_DBG("CLIENT fill_shm: crtc=%u, seq=%u, enabled=%u\n",
		 output->crtc_id, seq, layer_idx);

	return 0;
}

/*
 * _collect_fds - Gather DMA-BUF FDs from all enabled layers in an output
 * @output: Output
 * @fds:    Output FD array (caller-allocated)
 *
 * Return: Number of FDs collected.
 */
static int _collect_fds(struct mpp_disp_output *output, int *fds)
{
	int num_fds = 0;

	for (int i = 0; i < output->num_layers; i++) {
		struct mpp_disp_layer *layer = output->layers[i];
		int planes;

		if (!layer || !mpp_disp_layer_is_enabled(layer))
			continue;

		planes = layer->pending.buf_format
			? util_format_plane_count(layer->pending.buf_format) : 0;

		for (int p = 0; p < planes; p++) {
			if (layer->ipc_buf.fd[p] < 0)
				break;
			fds[num_fds++] = layer->ipc_buf.fd[p];
		}
	}

	return num_fds;
}

/*
 * _restore_commit_credit - Return a consumed back-pressure credit
 */
static void _restore_commit_credit(struct mpp_disp_device *dev, int ci)
{
	uint64_t val = 1;

	if (dev->commit_eventfds[ci] < 0)
		return;

	if (write(dev->commit_eventfds[ci], &val, sizeof(val)) < 0)
		DISP_WARN("Failed to restore commit credit: %s\n",
			  strerror(errno));
}

static int _ipc_executor_execute(struct mpp_disp_output *output,
				  uint32_t flags)
{
	struct mpp_disp_device *dev = output->device;
	struct mpp_disp_msg_header header;
	struct mpp_disp_commit_resp resp;
	int fds[MPP_DISP_MAX_LAYERS_PER_OUTPUT * 4];
	uint64_t eventfd_val;
	uint32_t req_seq;
	int num_fds;
	int ci;
	int ret;

	if (flags & ~IPC_SYNC_SUPPORTED_FLAGS) {
		DISP_ERR("Invalid flags 0x%x for IPC sync commit, supported: 0x%x\n",
			flags, IPC_SYNC_SUPPORTED_FLAGS);
		return -EINVAL;
	}

	if (dev->ipc_sock < 0) {
		DISP_ERR("IPC socket not connected\n");
		return -ENOTCONN;
	}

	if (!dev->shm_header) {
		DISP_ERR("Shared memory not initialized\n");
		return -ENOTCONN;
	}

	if (output->crtc_index < 0 ||
	    (uint32_t)output->crtc_index >= dev->shm_header->num_slots) {
		DISP_ERR("Invalid CRTC index %d\n", output->crtc_index);
		return -EINVAL;
	}
	ci = output->crtc_index;
	req_seq = __atomic_add_fetch(&dev->seq_num, 1, __ATOMIC_RELAXED);

	/* Step 1: Wait for this CRTC's SHM slot to be free (blocking) */
	if (dev->commit_eventfds[ci] >= 0) {
		ret = mpp_disp_transport_wait_readable(dev->commit_eventfds[ci],
						      MPP_DISP_SHM_SLOT_TIMEOUT_MS);
		if (ret < 0)
			return ret;
		ret = read(dev->commit_eventfds[ci], &eventfd_val,
			   sizeof(eventfd_val));
		if (ret < 0) {
			DISP_ERR("eventfd read failed: %s\n", strerror(errno));
			return -errno;
		}
	}

	/* Step 2: Fill this CRTC's SHM slot */
	ret = _fill_shm(output, dev->shm_header, req_seq);
	if (ret < 0) {
		_restore_commit_credit(dev, ci);
		return ret;
	}

	/* Step 3: Collect DMA-BUF FDs from output */
	num_fds = _collect_fds(output, fds);

	DISP_DBG("CLIENT commit: crtc=%u, fds=%d, seq=%u\n",
		 output->crtc_id, num_fds, req_seq);

	/* Step 4: Send doorbell + all FDs */
	memset(&header, 0, sizeof(header));
	header.magic = MPP_DISP_MSG_MAGIC;
	header.type = MPP_DISP_MSG_COMMIT_REQUEST;
	header.seq_num = req_seq;
	header.flags = (uint16_t)flags;
	header.crtc_id = output->crtc_id;
	header.payload_size = 0;

	ret = mpp_disp_transport_send(dev->ipc_sock, &header,
				    NULL, 0, fds, num_fds);
	if (ret < 0) {
		DISP_ERR("Failed to send commit doorbell: %d\n", ret);
		_restore_commit_credit(dev, ci);
		return ret;
	}

	/*
	 * Step 5: Receive the matching COMMIT_RESPONSE.  A response for a
	 * previously timed-out request may still be queued; discard it and
	 * keep waiting for this request's sequence number.
	 */
	for (;;) {
		ret = mpp_disp_transport_recv_timeout(dev->ipc_sock, &header,
						    &resp, sizeof(resp), NULL, 0,
						    NULL,
						    MPP_DISP_COMMIT_TIMEOUT_MS);
		if (ret < 0) {
			DISP_ERR("Failed to receive commit response: %d\n", ret);
			return ret;
		}

		if (header.type != MPP_DISP_MSG_COMMIT_RESPONSE) {
			DISP_ERR("Unexpected response type: %u\n", header.type);
			return -EPROTO;
		}

		if (resp.seq_num != req_seq) {
			DISP_WARN("Discard stale commit response: got seq=%u, want=%u\n",
				  resp.seq_num, req_seq);
			continue;
		}

		break;
	}

	DISP_DBG("Commit done: seq=%u, result=%d\n", resp.seq_num, resp.result);

	/* A TEST_ONLY commit was never applied: keep pending state pending. */
	if (resp.result >= 0 && !(flags & DRM_MODE_ATOMIC_TEST_ONLY))
		mpp_disp_output_swap_state(output);

	return resp.result;
}

/*
 * _clear_slot_eventfd - Unregister and close a slot's event_fd
 */
static void _clear_slot_eventfd(struct mpp_disp_device *dev, int ci, int fd)
{
	pthread_mutex_lock(&dev->async.lock);
	if (dev->async.slots[ci].event_fd == fd)
		dev->async.slots[ci].event_fd = -1;
	pthread_mutex_unlock(&dev->async.lock);

	close(fd);
}

/*
 * _ipc_executor_execute_async - IPC mode asynchronous commit
 * @output:       Output to commit
 * @flags:        DRM atomic commit flags (unused in IPC mode)
 * @out_event_fd: [out] eventfd for completion notification
 *
 * Synchronous portion (SHM fill + doorbell send) is identical to
 * _ipc_executor_execute, but instead of blocking on COMMIT_RESPONSE:
 *   - Creates an eventfd for async completion notification
 *   - Appends event_fd to the SCM_RIGHTS fd array (last position)
 *   - Sends COMMIT_ASYNC_REQUEST
 *   - Returns event_fd immediately
 *
 * The server signals the event_fd when this CRTC's commit completes and
 * writes result/ack_seq into the CRTC's SHM slot.
 *
 * Return: 0 on success, negative errno on failure.
 */
static int _ipc_executor_execute_async(struct mpp_disp_output *output,
					uint32_t flags, int *out_event_fd)
{
	struct mpp_disp_device *dev = output->device;
	struct mpp_disp_msg_header header;
	int fds[MPP_DISP_MAX_LAYERS_PER_OUTPUT * 4 + 1];
	uint64_t eventfd_val;
	uint32_t req_seq;
	int num_fds;
	int event_fd;
	int ci;
	int ret;

	if (flags & ~DRM_MODE_ATOMIC_ALLOW_MODESET) {
		DISP_ERR("Invalid flags 0x%x for IPC async commit, supported: 0x%x\n",
			flags, DRM_MODE_ATOMIC_ALLOW_MODESET);
		return -EINVAL;
	}

	if (!out_event_fd) {
		DISP_ERR("IPC async commit requires out_event_fd\n");
		return -EINVAL;
	}

	if (dev->ipc_sock < 0) {
		DISP_ERR("IPC socket not connected\n");
		return -ENOTCONN;
	}

	if (!dev->shm_header) {
		DISP_ERR("Shared memory not initialized\n");
		return -ENOTCONN;
	}

	if (output->crtc_index < 0 ||
	    (uint32_t)output->crtc_index >= dev->shm_header->num_slots) {
		DISP_ERR("Invalid CRTC index %d\n", output->crtc_index);
		return -EINVAL;
	}
	ci = output->crtc_index;
	req_seq = dev->async.slots[ci].req_seq;

	event_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
	if (event_fd < 0) {
		DISP_ERR("Failed to create async eventfd: %s\n", strerror(errno));
		return -errno;
	}

	/* Register before sending so the completion path can find it */
	pthread_mutex_lock(&dev->async.lock);
	dev->async.slots[ci].event_fd = event_fd;
	pthread_mutex_unlock(&dev->async.lock);

	/* Step 1: Wait for this CRTC's SHM slot to be free (blocking) */
	if (dev->commit_eventfds[ci] >= 0) {
		ret = mpp_disp_transport_wait_readable(dev->commit_eventfds[ci],
						      MPP_DISP_SHM_SLOT_TIMEOUT_MS);
		if (ret < 0) {
			_clear_slot_eventfd(dev, ci, event_fd);
			return ret;
		}
		ret = read(dev->commit_eventfds[ci], &eventfd_val,
			   sizeof(eventfd_val));
		if (ret < 0) {
			DISP_ERR("eventfd read failed: %s\n", strerror(errno));
			_clear_slot_eventfd(dev, ci, event_fd);
			return -errno;
		}
	}

	/* Step 2: Fill this CRTC's SHM slot */
	ret = _fill_shm(output, dev->shm_header, req_seq);
	if (ret < 0) {
		_restore_commit_credit(dev, ci);
		_clear_slot_eventfd(dev, ci, event_fd);
		return ret;
	}

	/* Step 3: Collect DMA-BUF FDs from output */
	num_fds = _collect_fds(output, fds);

	/* Step 4: Append event_fd as the last fd in SCM_RIGHTS array */
	fds[num_fds] = event_fd;
	num_fds++;

	DISP_DBG("CLIENT async commit: crtc=%u, dma_fds=%d, eventfd=%d, seq=%u\n",
		 output->crtc_id, num_fds - 1, event_fd, req_seq);

	/* Step 5: Send async doorbell + DMA-BUF FDs + event_fd */
	memset(&header, 0, sizeof(header));
	header.magic = MPP_DISP_MSG_MAGIC;
	header.type = MPP_DISP_MSG_COMMIT_ASYNC_REQUEST;
	header.seq_num = req_seq;
	header.flags = (uint16_t)flags;
	header.crtc_id = output->crtc_id;
	header.payload_size = 0;

	ret = mpp_disp_transport_send(dev->ipc_sock, &header,
				    NULL, 0, fds, num_fds);
	if (ret < 0) {
		DISP_ERR("Failed to send async doorbell: %d\n", ret);
		_restore_commit_credit(dev, ci);
		_clear_slot_eventfd(dev, ci, event_fd);
		return ret;
	}

	/* Return immediately — server will signal event_fd on completion */
	*out_event_fd = event_fd;

	DISP_DBG("Async commit sent: eventfd=%d\n", event_fd);
	return 0;
}

static void _ipc_executor_destroy(struct mpp_disp_device *dev)
{
	if (dev->ipc_sock >= 0) {
		DISP_INFO("Closing IPC socket: fd=%d\n", dev->ipc_sock);
		close(dev->ipc_sock);
		dev->ipc_sock = -1;
	}
}

const struct commit_executor ipc_executor = {
	.init          = _ipc_executor_init,
	.execute       = _ipc_executor_execute,
	.execute_async = _ipc_executor_execute_async,
	.destroy       = _ipc_executor_destroy,
};
