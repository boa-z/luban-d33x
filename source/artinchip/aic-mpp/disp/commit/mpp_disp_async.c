/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 */

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#include "mpp_disp_internal.h"
#include "../planner/mpp_disp_planner.h"
#include "../ipc/mpp_disp_protocol.h"
#include "mpp_disp_commit.h"

/**
 * DOC: overview
 *
 * MPP Display - Async Commit Completion
 *
 * Handles asynchronous commit completion for both Direct and IPC modes.
 * Each output owns one in-flight slot, so two outputs can complete
 * independently.
 *
 * Design notes:
 *   - Direct mode: DRM page_flip events arrive on drm_fd, dispatched by
 *     drmModeHandleEvents() inside the completion thread.  Each commit
 *     carries a per-commit context as drmModeAtomicCommit() user_data.
 *   - IPC mode: the server signals the per-commit eventfd and writes
 *     result/ack_seq into the CRTC's SHM slot.  Eventfd mode reads the
 *     result in mpp_disp_eventfd_wait(); callback mode reads it here.
 *   - Completion thread is lazily created on first Direct async commit
 *     or first callback commit.
 */

/*
 * _ipc_read_result - Read the result of the current IPC submission
 *
 * Caller must ensure slot->output is valid.  ack_seq must match req_seq;
 * otherwise the completion is stale/missing and -EPROTO is returned.
 */
static int32_t _ipc_read_result(struct mpp_disp_device *dev,
				struct mpp_disp_async_slot *slot)
{
	struct mpp_disp_shm_slot *shm_slot;
	uint32_t ack;
	int ci;

	if (!slot->output)
		return -EPROTO;

	ci = slot->output->crtc_index;
	if (!dev->shm_header || ci < 0 ||
	    (uint32_t)ci >= dev->shm_header->num_slots)
		return -EPROTO;

	shm_slot = &dev->shm_header->slots[ci];
	ack = __atomic_load_n(&shm_slot->ack_seq, __ATOMIC_ACQUIRE);
	if (ack != slot->req_seq) {
		DISP_ERR("Async completion seq mismatch: ack=%u, req=%u\n",
			 ack, slot->req_seq);
		return -EPROTO;
	}

	return __atomic_load_n(&shm_slot->result, __ATOMIC_RELAXED);
}

/**
 * mpp_disp_async_slot_complete - Complete one output's async commit
 * @dev:    Device that completed the commit
 * @slot:   Per-output in-flight slot
 * @result: 0 on success, negative errno on failure
 *
 * On success, promotes pending -> committed and advances the planner.
 * Clears the slot, closes internal IPC callback eventfds, and invokes
 * the callback outside the lock.
 */
void mpp_disp_async_slot_complete(struct mpp_disp_device *dev,
				  struct mpp_disp_async_slot *slot, int result)
{
	mpp_disp_commit_cb_fn cb = NULL;
	void *cb_data = NULL;
	int close_fd = -1;

	if (!dev || !slot)
		return;

	pthread_mutex_lock(&dev->async.lock);

	if (slot->mode == MPP_DISP_ASYNC_NONE) {
		pthread_mutex_unlock(&dev->async.lock);
		return;
	}

	/*
	 * Direct mode: signal the user-visible eventfd.  IPC mode: the server
	 * already signaled it, so do not write again.
	 */
	if (dev->commit_mode == MPP_DISP_COMMIT_DIRECT &&
	    slot->mode == MPP_DISP_ASYNC_EVENTFD && slot->event_fd >= 0) {
		uint64_t val = 1;

		if (write(slot->event_fd, &val, sizeof(val)) < 0)
			DISP_WARN("Failed to signal async eventfd: %s\n",
				  strerror(errno));
	}

	/* On success, advance planner baseline and promote layer state */
	if (result >= 0 && slot->output) {
		mpp_disp_output_swap_state(slot->output);

		if (slot->output->planner)
			mpp_disp_planner_commit(slot->output->planner);
	}

	if (slot->mode == MPP_DISP_ASYNC_CALLBACK) {
		cb = slot->cb;
		cb_data = slot->cb_data;

		/* IPC callback owns its internal eventfd; close it here. */
		if (dev->commit_mode == MPP_DISP_COMMIT_IPC &&
		    slot->event_fd >= 0)
			close_fd = slot->event_fd;
	}

	slot->mode = MPP_DISP_ASYNC_NONE;
	slot->output = NULL;
	slot->cb = NULL;
	slot->cb_data = NULL;
	slot->event_fd = -1;
	slot->req_seq = 0;
	pthread_mutex_unlock(&dev->async.lock);

	if (close_fd >= 0)
		close(close_fd);

	/* Invoke callback outside the lock to avoid deadlock */
	if (cb)
		cb(dev, result, cb_data);
}

/**
 * mpp_disp_async_wakeup - Wake completion thread from epoll_wait
 * @dev: Device context
 *
 * Called by the main thread after submitting a new async commit, so the
 * completion thread immediately sees the new slot eventfd and adds it
 * to epoll.  Safe to call when the thread is not running (no-op).
 */
void mpp_disp_async_wakeup(struct mpp_disp_device *dev)
{
	if (!dev || dev->async.wakeup_fd < 0)
		return;

	uint64_t val = 1;

	if (write(dev->async.wakeup_fd, &val, sizeof(val)) < 0)
		DISP_WARN("Failed to wake completion thread: %s\n",
			  strerror(errno));
}

/*
 * _page_flip_handler - DRM page-flip event callback (Direct mode)
 *
 * The per-commit context identifies the exact output that completed.
 */
static void _page_flip_handler(int fd, unsigned int sequence,
			       unsigned int tv_sec, unsigned int tv_usec,
			       unsigned int crtc_id, void *user_data)
{
	struct mpp_disp_direct_ctx *ctx = user_data;
	struct mpp_disp_device *dev = ctx->dev;

	(void)fd;
	(void)sequence;
	(void)tv_sec;
	(void)tv_usec;
	(void)crtc_id;

	if (ctx->slot->direct == ctx)
		ctx->slot->direct = NULL;

	mpp_disp_async_slot_complete(dev, ctx->slot, 0);

	drmModeAtomicFree(ctx->req);
	free(ctx);
}

/*
 * _completion_thread_func - Epoll-based completion thread
 *
 * Watches:
 *   - exit pipe
 *   - wakeup_fd: main thread signals a new async commit
 *   - drm_fd (Direct): page-flip events
 *   - per-slot eventfds (IPC callback): server signaled completion
 */
static void *_completion_thread_func(void *arg)
{
	struct mpp_disp_device *dev = arg;
	struct epoll_event events[MPP_DISP_MAX_CRTCS + 4];
	int tracked[MPP_DISP_MAX_CRTCS];
	int ep;

	for (int i = 0; i < MPP_DISP_MAX_CRTCS; i++)
		tracked[i] = -1;

	ep = epoll_create1(EPOLL_CLOEXEC);
	if (ep < 0) {
		DISP_ERR("epoll_create1 failed: %s\n", strerror(errno));
		return NULL;
	}

	struct epoll_event pipe_ev = {
		.events = EPOLLIN,
		.data.fd = dev->async.pipe[0],
	};

	if (epoll_ctl(ep, EPOLL_CTL_ADD, dev->async.pipe[0], &pipe_ev) < 0) {
		DISP_ERR("epoll_ctl ADD pipe failed: %s\n", strerror(errno));
		close(ep);
		return NULL;
	}

	struct epoll_event wakeup_ev = {
		.events = EPOLLIN,
		.data.fd = dev->async.wakeup_fd,
	};

	epoll_ctl(ep, EPOLL_CTL_ADD, dev->async.wakeup_fd, &wakeup_ev);

	if (dev->commit_mode == MPP_DISP_COMMIT_DIRECT) {
		struct epoll_event drm_ev = {
			.events = EPOLLIN,
			.data.fd = dev->drm_fd,
		};

		epoll_ctl(ep, EPOLL_CTL_ADD, dev->drm_fd, &drm_ev);
	}

	drmEventContext evctx = {
		.version = 3,
		.page_flip_handler2 = _page_flip_handler,
	};

	while (dev->async.running) {
		/*
		 * IPC: keep epoll in sync with the per-slot eventfds.
		 * Direct: page flips arrive on drm_fd, no slot fds needed.
		 */
		if (dev->commit_mode != MPP_DISP_COMMIT_DIRECT) {
			pthread_mutex_lock(&dev->async.lock);
			for (int i = 0; i < MPP_DISP_MAX_CRTCS; i++) {
				struct mpp_disp_async_slot *slot =
					&dev->async.slots[i];
				int fd = slot->event_fd;

				/* Only callback slots are consumed here. */
				if (slot->mode != MPP_DISP_ASYNC_CALLBACK)
					fd = -1;

				if (fd == tracked[i])
					continue;

				if (tracked[i] >= 0)
					epoll_ctl(ep, EPOLL_CTL_DEL,
						  tracked[i], NULL);

				if (fd >= 0) {
					struct epoll_event fev = {
						.events = EPOLLIN,
						.data.fd = fd,
					};

					epoll_ctl(ep, EPOLL_CTL_ADD, fd, &fev);
				}
				tracked[i] = fd;
			}
			pthread_mutex_unlock(&dev->async.lock);
		}

		int nfds = epoll_wait(ep, events,
				      (int)ARRAY_SIZE(events), -1);

		for (int i = 0; i < nfds; i++) {
			int fd = events[i].data.fd;

			/* Exit signal */
			if (fd == dev->async.pipe[0])
				goto out;

			/* Wakeup signal: drain and re-check slots */
			if (fd == dev->async.wakeup_fd) {
				uint64_t val;

				read(dev->async.wakeup_fd, &val, sizeof(val));
				continue;
			}

			/* Direct mode: DRM page-flip event */
			if (fd == dev->drm_fd) {
				drmHandleEvent(dev->drm_fd, &evctx);
				continue;
			}

			/* IPC: one slot's completion eventfd */
			for (int s = 0; s < MPP_DISP_MAX_CRTCS; s++) {
				struct mpp_disp_async_slot *slot;
				uint64_t val;
				int32_t result;

				if (tracked[s] != fd)
					continue;

				read(fd, &val, sizeof(val));
				epoll_ctl(ep, EPOLL_CTL_DEL, fd, NULL);
				tracked[s] = -1;

				pthread_mutex_lock(&dev->async.lock);
				slot = &dev->async.slots[s];
				if (slot->mode != MPP_DISP_ASYNC_CALLBACK ||
				    slot->event_fd != fd) {
					pthread_mutex_unlock(&dev->async.lock);
					break;
				}
				result = _ipc_read_result(dev, slot);
				pthread_mutex_unlock(&dev->async.lock);

				mpp_disp_async_slot_complete(dev, slot, result);
				break;
			}
		}
	}

out:
	for (int i = 0; i < MPP_DISP_MAX_CRTCS; i++) {
		if (tracked[i] >= 0)
			epoll_ctl(ep, EPOLL_CTL_DEL, tracked[i], NULL);
	}

	close(ep);
	DISP_DBG("Completion thread exiting\n");
	return NULL;
}

/**
 * mpp_disp_async_ensure_completion_thread - Lazily create completion thread
 * @dev: Device context
 *
 * Returns 0 if the thread already exists or was created successfully.
 * Returns negative errno on failure.
 */
int mpp_disp_async_ensure_completion_thread(struct mpp_disp_device *dev)
{
	int ret;

	/*
	 * Two outputs may submit their first async commit concurrently, so
	 * the check, state update and resource creation must be atomic with
	 * respect to dev->async.lock.
	 */
	pthread_mutex_lock(&dev->async.lock);

	if (dev->async.thread_running) {
		pthread_mutex_unlock(&dev->async.lock);
		return 0;
	}

	if (pipe(dev->async.pipe) < 0) {
		ret = -errno;
		DISP_ERR("Failed to create completion pipe: %s\n",
			strerror(errno));
		goto out;
	}

	/* Wakeup eventfd: main thread signals this when a new commit is queued */
	dev->async.wakeup_fd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
	if (dev->async.wakeup_fd < 0) {
		ret = -errno;
		DISP_ERR("Failed to create wakeup eventfd: %s\n",
			strerror(errno));
		close(dev->async.pipe[0]);
		close(dev->async.pipe[1]);
		dev->async.pipe[0] = -1;
		dev->async.pipe[1] = -1;
		goto out;
	}

	dev->async.running = true;
	dev->async.thread_running = true;

	ret = pthread_create(&dev->async.thread, NULL,
			     _completion_thread_func, dev);
	if (ret != 0) {
		DISP_ERR("Failed to create completion thread: %s\n",
			strerror(ret));
		ret = -ret;
		dev->async.thread_running = false;
		dev->async.running = false;
		close(dev->async.wakeup_fd);
		dev->async.wakeup_fd = -1;
		close(dev->async.pipe[0]);
		close(dev->async.pipe[1]);
		dev->async.pipe[0] = -1;
		dev->async.pipe[1] = -1;
		goto out;
	}

	DISP_DBG("Completion thread created\n");

out:
	pthread_mutex_unlock(&dev->async.lock);
	return ret;
}

/**
 * mpp_disp_eventfd_wait - Block until an async commit eventfd signals
 * @dev:        Device that initiated the async commit
 * @event_fd:   eventfd returned by mpp_disp_commit_async()
 * @timeout_ms: Timeout in milliseconds (-1 for infinite)
 *
 * On success, returns the commit result and closes @event_fd.
 * On timeout, returns -ETIMEDOUT and keeps the output's in-flight slot
 * and @event_fd alive, so the caller may wait again on the same fd.
 *
 * Return: 0 or commit result on success, -ETIMEDOUT on timeout,
 *         negative errno on error.
 */
int mpp_disp_eventfd_wait(struct mpp_disp_device *dev, int event_fd,
			  int timeout_ms)
{
	struct pollfd pfd = { .fd = event_fd, .events = POLLIN };
	struct mpp_disp_async_slot *slot = NULL;
	uint64_t val;
	int32_t result;
	int ret;
	int i;

	if (!dev || event_fd < 0)
		return -EINVAL;

	ret = poll(&pfd, 1, timeout_ms);
	if (ret == 0) {
		/* Final non-blocking check: the result may have just landed. */
		ret = poll(&pfd, 1, 0);
		if (ret == 0)
			return -ETIMEDOUT;
	}
	if (ret < 0)
		return -errno;

	if (pfd.revents & POLLNVAL)
		return -EBADF;
	if (pfd.revents & POLLERR)
		return -EIO;

	read(event_fd, &val, sizeof(val));

	pthread_mutex_lock(&dev->async.lock);
	for (i = 0; i < MPP_DISP_MAX_CRTCS; i++) {
		if (dev->async.slots[i].event_fd == event_fd &&
		    dev->async.slots[i].mode == MPP_DISP_ASYNC_EVENTFD) {
			slot = &dev->async.slots[i];
			break;
		}
	}

	if (!slot) {
		pthread_mutex_unlock(&dev->async.lock);
		close(event_fd);

		/* Direct: the completion thread already finished this slot. */
		return dev->commit_mode == MPP_DISP_COMMIT_DIRECT ? 0 : -EPROTO;
	}

	if (dev->commit_mode == MPP_DISP_COMMIT_IPC) {
		result = _ipc_read_result(dev, slot);

		if (result >= 0 && slot->output) {
			mpp_disp_output_swap_state(slot->output);

			if (slot->output->planner)
				mpp_disp_planner_commit(slot->output->planner);
		}
	} else {
		/* Direct: completion thread owns the state transition. */
		result = 0;
	}

	slot->mode = MPP_DISP_ASYNC_NONE;
	slot->output = NULL;
	slot->event_fd = -1;
	slot->req_seq = 0;
	pthread_mutex_unlock(&dev->async.lock);

	close(event_fd);
	return result;
}

/**
 * mpp_disp_eventfd_status - Non-blocking eventfd status query
 * @event_fd: eventfd returned by mpp_disp_commit_async()
 *
 * Return: 1 if completed, 0 if pending, negative errno on error.
 * Does NOT close the event_fd.
 */
int mpp_disp_eventfd_status(int event_fd)
{
	struct pollfd pfd = { .fd = event_fd, .events = POLLIN };
	int ret;

	if (event_fd < 0)
		return -EINVAL;

	ret = poll(&pfd, 1, 0);
	if (ret < 0)
		return -errno;

	return ret > 0 ? 1 : 0;
}

/**
 * mpp_disp_async_init - Initialize async commit state for a device
 *
 * Return: 0 on success, negative errno on failure.
 */
int mpp_disp_async_init(struct mpp_disp_device *dev)
{
	int ret;

	if (!dev)
		return -EINVAL;

	ret = pthread_mutex_init(&dev->async.lock, NULL);
	if (ret != 0) {
		DISP_ERR("Failed to init async.lock: %s\n", strerror(ret));
		return -ret;
	}

	ret = pthread_mutex_init(&dev->ipc_sync_lock, NULL);
	if (ret != 0) {
		DISP_ERR("Failed to init ipc_sync_lock: %s\n", strerror(ret));
		pthread_mutex_destroy(&dev->async.lock);
		return -ret;
	}

	for (int i = 0; i < MPP_DISP_MAX_CRTCS; i++) {
		struct mpp_disp_async_slot *slot = &dev->async.slots[i];

		slot->mode = MPP_DISP_ASYNC_NONE;
		slot->output = NULL;
		slot->event_fd = -1;
		slot->cb = NULL;
		slot->cb_data = NULL;
		slot->req_seq = 0;
		slot->sync_in_flight = false;
		slot->direct = NULL;
	}

	dev->async.thread_running = false;
	dev->async.wakeup_fd = -1;
	dev->async.running = false;

	return 0;
}

/**
 * mpp_disp_async_cleanup - Tear down async commit state
 *
 * Stops the completion thread, then drains and closes any residual
 * per-output eventfd and Direct per-commit context.
 */
void mpp_disp_async_cleanup(struct mpp_disp_device *dev)
{
	if (!dev)
		return;

	/* Stop completion thread first */
	if (dev->async.thread_running) {
		dev->async.running = false;

		uint8_t dummy = 1;

		if (write(dev->async.pipe[1], &dummy, 1) < 0)
			DISP_WARN("Failed to signal completion thread: %s\n",
				  strerror(errno));

		pthread_join(dev->async.thread, NULL);
		close(dev->async.pipe[0]);
		close(dev->async.pipe[1]);
		dev->async.thread_running = false;
	}

	pthread_mutex_lock(&dev->async.lock);
	for (int i = 0; i < MPP_DISP_MAX_CRTCS; i++) {
		struct mpp_disp_async_slot *slot = &dev->async.slots[i];

		if (slot->event_fd >= 0) {
			struct pollfd pfd = {
				.fd = slot->event_fd,
				.events = POLLIN,
			};

			if (poll(&pfd, 1, 0) > 0) {
				uint64_t val;

				read(slot->event_fd, &val, sizeof(val));
				DISP_DBG("Drained residual eventfd on cleanup\n");
			}
			close(slot->event_fd);
			slot->event_fd = -1;
		}

		if (slot->direct) {
			if (slot->direct->req)
				drmModeAtomicFree(slot->direct->req);
			free(slot->direct);
			slot->direct = NULL;
		}

		slot->mode = MPP_DISP_ASYNC_NONE;
		slot->output = NULL;
		slot->cb = NULL;
		slot->cb_data = NULL;
	}
	pthread_mutex_unlock(&dev->async.lock);

	if (dev->async.wakeup_fd >= 0) {
		close(dev->async.wakeup_fd);
		dev->async.wakeup_fd = -1;
	}

	pthread_mutex_destroy(&dev->async.lock);
	pthread_mutex_destroy(&dev->ipc_sync_lock);

	DISP_DBG("Async cleanup complete\n");
}
