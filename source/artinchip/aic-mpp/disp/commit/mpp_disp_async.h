/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 */

/**
 * DOC: overview
 *
 * MPP Display - Async Commit Interface
 *
 * Asynchronous commit mode enumeration and internal helper declarations
 * for managing async commit lifecycle (init, completion, wakeup, cleanup).
 *
 * Implementation lives in commit/mpp_disp_async.c.
 */

#ifndef __MPP_DISP_ASYNC_H__
#define __MPP_DISP_ASYNC_H__

struct mpp_disp_device;
struct mpp_disp_async_slot;

/*
 * Async commit mode enumeration.
 *
 * Tracks whether an output's async commit is in-flight and which
 * notification mechanism (eventfd or callback) is being used.
 * Eventfd and callback modes share the same per-output in-flight slot
 * and are mutually exclusive.
 */
enum mpp_disp_async_mode {
	MPP_DISP_ASYNC_NONE = 0,     /* Idle, no in-flight commit */
	MPP_DISP_ASYNC_EVENTFD,        /* Eventfd mode in-flight */
	MPP_DISP_ASYNC_CALLBACK,     /* Callback mode in-flight */
};

/* Async commit internal helpers (mpp_disp_async.c) */
int mpp_disp_async_init(struct mpp_disp_device *dev);
void mpp_disp_async_cleanup(struct mpp_disp_device *dev);
int mpp_disp_async_ensure_completion_thread(struct mpp_disp_device *dev);
void mpp_disp_async_slot_complete(struct mpp_disp_device *dev,
				  struct mpp_disp_async_slot *slot, int result);
void mpp_disp_async_wakeup(struct mpp_disp_device *dev);

#endif /* __MPP_DISP_ASYNC_H__ */
