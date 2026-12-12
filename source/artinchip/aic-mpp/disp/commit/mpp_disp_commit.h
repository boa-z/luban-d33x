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
 * MPP Display - Commit Executor Interface
 */

#ifndef __MPP_DISP_COMMIT_H__
#define __MPP_DISP_COMMIT_H__

/* Forward declarations — full definitions in mpp_disp_internal.h */
struct mpp_disp_device;
struct mpp_disp_output;

/* Commit mode enumeration */
enum mpp_disp_commit_mode {
	MPP_DISP_COMMIT_DIRECT,      /* Direct commit: immediate atomic commit */
	MPP_DISP_COMMIT_IPC,         /* IPC commit: send to server via IPC */
};

/**
 * struct commit_executor - Commit executor vtable
 *
 * Two implementations: direct_executor (in-process DRM atomic)
 * and ipc_executor (IPC to server process).
 *
 * execute() commits a single output via DRM atomic / IPC.
 *
 * execute_async() is the non-blocking variant: it queues the commit and
 * returns an eventfd via @out_eventfd.  The eventfd signals when the commit
 * completes.  @out_eventfd may be NULL to skip eventfd creation.
 */
struct commit_executor {
	int (*init)(struct mpp_disp_device *dev, const char *config);
	int (*execute)(struct mpp_disp_output *output, uint32_t flags);
	int (*execute_async)(struct mpp_disp_output *output,
			     uint32_t flags, int *out_eventfd);
	void (*destroy)(struct mpp_disp_device *dev);
};

/* Direct Commit executor (commit/mpp_disp_commit_direct.c) */
extern const struct commit_executor direct_executor;

/* IPC Commit executor (commit/mpp_disp_commit_ipc.c) */
extern const struct commit_executor ipc_executor;

#endif /* __MPP_DISP_COMMIT_H__ */
