/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 */

#include <string.h>
#include <unistd.h>

#include "mpp_disp_internal.h"

/**
 * DOC: overview
 *
 * MPP Display - Public Commit API
 *
 * Synchronous and asynchronous commit entry points.
 * Dispatches to the configured commit executor (direct or IPC).
 *
 * In-flight granularity is one commit per output:
 *   - mpp_disp_commit[_async[_cb]]() returns -EBUSY only if that
 *     output already has a commit in flight
 *   - eventfd and callback modes share the output's single slot
 *   - different outputs may be committed concurrently
 *
 * The per-output in-flight slot is claimed before ipc_sync_lock is taken,
 * so a second sync commit on a busy output returns -EBUSY instead of
 * queueing behind the socket lock.  ipc_sync_lock serializes only the
 * send/wait of sync commits to different outputs, because the socket
 * carries a single response stream.
 */

/*
 * _validate_commit_params - Common parameter validation for all commit paths
 * @output: Output to validate
 *
 * Checks: non-NULL output, output belongs to a device with executor.
 *
 * Return: device pointer on success, NULL on failure (with DISP_ERR logged).
 */
static struct mpp_disp_device *
_validate_commit_params(struct mpp_disp_output *output)
{
	if (!output || !output->device) {
		DISP_ERR("Invalid output\n");
		return NULL;
	}

	if (!output->device->executor) {
		DISP_ERR("No commit executor configured\n");
		return NULL;
	}

	return output->device;
}

/*
 * _slot_for_output - Return the async slot owned by an output
 */
static struct mpp_disp_async_slot *
_slot_for_output(struct mpp_disp_output *output)
{
	struct mpp_disp_device *dev = output->device;

	if (output->crtc_index < 0 ||
	    output->crtc_index >= MPP_DISP_MAX_CRTCS) {
		DISP_ERR("Invalid CRTC index %d\n", output->crtc_index);
		return NULL;
	}

	return &dev->async.slots[output->crtc_index];
}

/**
 * mpp_disp_commit - Synchronous atomic commit
 *
 * Blocks until the commit completes.  Returns -EBUSY if this output
 * already has an async (eventfd or callback) or sync commit in flight.
 */
int mpp_disp_commit(struct mpp_disp_output *output, uint32_t flags)
{
	struct mpp_disp_device *dev;
	struct mpp_disp_async_slot *slot;
	bool ipc;
	int ret;

	dev = _validate_commit_params(output);
	if (!dev)
		return -EINVAL;

	slot = _slot_for_output(output);
	if (!slot)
		return -EINVAL;

	ipc = dev->commit_mode == MPP_DISP_COMMIT_IPC;

	pthread_mutex_lock(&dev->async.lock);
	if (slot->mode != MPP_DISP_ASYNC_NONE || slot->sync_in_flight) {
		pthread_mutex_unlock(&dev->async.lock);
		DISP_ERR("Sync commit rejected: output busy (mode=%d)\n",
			slot->mode);
		return -EBUSY;
	}
	slot->sync_in_flight = true;
	pthread_mutex_unlock(&dev->async.lock);

	if (ipc)
		pthread_mutex_lock(&dev->ipc_sync_lock);

	ret = dev->executor->execute(output, flags);

	pthread_mutex_lock(&dev->async.lock);
	slot->sync_in_flight = false;
	pthread_mutex_unlock(&dev->async.lock);

	if (ipc)
		pthread_mutex_unlock(&dev->ipc_sync_lock);

	return ret;
}

/**
 * mpp_disp_commit_async - Asynchronous commit with eventfd notification
 *
 * Queues the commit and returns immediately with an event_fd.
 * The eventfd signals when this output's commit completes.
 * Returns -EBUSY if this output already has a commit in flight.
 */
int mpp_disp_commit_async(struct mpp_disp_output *output,
			  uint32_t flags, int *event_fd)
{
	struct mpp_disp_device *dev;
	struct mpp_disp_async_slot *slot;
	int ret;

	if (!event_fd)
		return -EINVAL;

	dev = _validate_commit_params(output);
	if (!dev)
		return -EINVAL;

	if (!dev->executor->execute_async) {
		DISP_ERR("Executor does not support async commit\n");
		return -ENOTSUP;
	}

	slot = _slot_for_output(output);
	if (!slot)
		return -EINVAL;

	pthread_mutex_lock(&dev->async.lock);

	/* Mutual exclusion: this output must be idle */
	if (slot->mode != MPP_DISP_ASYNC_NONE || slot->sync_in_flight) {
		pthread_mutex_unlock(&dev->async.lock);
		DISP_ERR("Async commit rejected: output busy (mode=%d)\n",
			slot->mode);
		return -EBUSY;
	}

	/* Reserve the slot */
	slot->mode = MPP_DISP_ASYNC_EVENTFD;
	slot->output = output;
	slot->req_seq = __atomic_add_fetch(&dev->seq_num, 1,
					   __ATOMIC_RELAXED);
	pthread_mutex_unlock(&dev->async.lock);

	/*
	 * Direct mode: DRM page-flip events arrive on drm_fd and must be
	 * dispatched by drmHandleEvent() to drive the completion path.
	 * IPC mode: the server signals the eventfd directly, so eventfd
	 * mode needs no completion thread.
	 */
	if (dev->commit_mode == MPP_DISP_COMMIT_DIRECT) {
		ret = mpp_disp_async_ensure_completion_thread(dev);
		if (ret < 0) {
			pthread_mutex_lock(&dev->async.lock);
			slot->mode = MPP_DISP_ASYNC_NONE;
			slot->output = NULL;
			pthread_mutex_unlock(&dev->async.lock);
			return ret;
		}
	}

	ret = dev->executor->execute_async(output, flags, event_fd);
	if (ret < 0) {
		/* Failed to queue: release the slot */
		pthread_mutex_lock(&dev->async.lock);
		slot->mode = MPP_DISP_ASYNC_NONE;
		slot->output = NULL;
		slot->event_fd = -1;
		pthread_mutex_unlock(&dev->async.lock);
		return ret;
	}

	return 0;
}

/**
 * mpp_disp_commit_async_cb - Asynchronous commit with callback notification
 *
 * Queues the commit and returns immediately.  When this output's commit
 * completes, the callback is invoked from the completion thread.
 * Returns -EBUSY if this output already has a commit in flight.
 */
int mpp_disp_commit_async_cb(struct mpp_disp_output *output,
			    uint32_t flags,
			    mpp_disp_commit_cb_fn cb, void *user_data)
{
	struct mpp_disp_device *dev;
	struct mpp_disp_async_slot *slot;
	int event_fd, ret;
	int *efd_ptr;

	if (!cb)
		return -EINVAL;

	dev = _validate_commit_params(output);
	if (!dev)
		return -EINVAL;

	if (!dev->executor->execute_async) {
		DISP_ERR("Executor does not support async commit\n");
		return -ENOTSUP;
	}

	slot = _slot_for_output(output);
	if (!slot)
		return -EINVAL;

	pthread_mutex_lock(&dev->async.lock);

	/* Mutual exclusion: this output must be idle */
	if (slot->mode != MPP_DISP_ASYNC_NONE || slot->sync_in_flight) {
		pthread_mutex_unlock(&dev->async.lock);
		DISP_ERR("Async cb commit rejected: output busy (mode=%d)\n",
			slot->mode);
		return -EBUSY;
	}

	/* Reserve the slot and store callback */
	slot->mode = MPP_DISP_ASYNC_CALLBACK;
	slot->output = output;
	slot->cb = cb;
	slot->cb_data = user_data;
	slot->req_seq = __atomic_add_fetch(&dev->seq_num, 1,
					   __ATOMIC_RELAXED);
	pthread_mutex_unlock(&dev->async.lock);

	/* Callback mode always needs the completion thread. */
	ret = mpp_disp_async_ensure_completion_thread(dev);
	if (ret < 0) {
		pthread_mutex_lock(&dev->async.lock);
		slot->mode = MPP_DISP_ASYNC_NONE;
		slot->output = NULL;
		slot->cb = NULL;
		slot->cb_data = NULL;
		pthread_mutex_unlock(&dev->async.lock);
		return ret;
	}

	/*
	 * Direct mode: page_flip_handler fires completion directly,
	 * no eventfd needed.  IPC mode: eventfd is the server→client
	 * notification channel.
	 */
	efd_ptr = (dev->commit_mode == MPP_DISP_COMMIT_DIRECT) ? NULL : &event_fd;
	ret = dev->executor->execute_async(output, flags, efd_ptr);
	if (ret < 0) {
		pthread_mutex_lock(&dev->async.lock);
		slot->mode = MPP_DISP_ASYNC_NONE;
		slot->output = NULL;
		slot->cb = NULL;
		slot->cb_data = NULL;
		slot->event_fd = -1;
		pthread_mutex_unlock(&dev->async.lock);
		return ret;
	}

	/*
	 * Wake completion thread so it immediately tracks the new event_fd
	 * (adds it to epoll).  Without this, the thread may be blocked in
	 * epoll_wait(-1) and would only pick up the eventfd when another
	 * event happens to fire, adding latency to callback timing.
	 */
	mpp_disp_async_wakeup(dev);

	return 0;
}
