/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 */

#ifndef __MPP_DISP_CLIENT_H__
#define __MPP_DISP_CLIENT_H__

#include <stdint.h>

/**
 * DOC: overview
 *
 * MPP Display - IPC Client Interface
 */

struct mpp_disp_device;

/**
 * mpp_disp_client_register - Register with the display IPC server
 * @dev: Device context (must have ipc_sock connected and commit_mode IPC)
 *
 * Sends empty registration request; server identifies client by socket fd.
 * Receives client_id, eventfd (via SCM_RIGHTS), and shared-memory name,
 * then maps the single-slot SHM region.
 *
 * Return: 0 on success, negative errno on failure.
 */
int mpp_disp_client_register(struct mpp_disp_device *dev);

/**
 * mpp_disp_client_unregister - Unregister from the display IPC server
 * @dev: Device context
 *
 * Sends an unregister message, closes the eventfd, unmaps shared memory,
 * and resets client state.  Safe to call on a partially-initialised @dev.
 */
void mpp_disp_client_unregister(struct mpp_disp_device *dev);

#endif /* __MPP_DISP_CLIENT_H__ */
