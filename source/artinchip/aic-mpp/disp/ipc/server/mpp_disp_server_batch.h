/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 */

#ifndef __MPP_DISP_SERVER_BATCH_H__
#define __MPP_DISP_SERVER_BATCH_H__

#include <stdint.h>
#include <stdbool.h>

/**
 * DOC: overview
 *
 * MPP Display - Server Batch Commit Processing
 *
 * Per-CRTC batch commit dispatch driven by ArtInChip line events.
 * Pending commits from multiple clients are batched and executed
 * when the display hardware reaches the programmed scanline.
 */

struct mpp_disp_server;
struct mpp_disp_client;

int  mpp_disp_server_batch_init(struct mpp_disp_server *server);
void mpp_disp_server_batch_cleanup(struct mpp_disp_server *server);

/**
 * mpp_disp_server_batch_enqueue - Queue one client commit for a CRTC
 * @server:     Server context
 * @client:     Submitting client
 * @crtc_index: Target CRTC index
 * @seq_num:    Doorbell sequence number
 * @flags:      DRM atomic commit flags
 * @mode_sync:  true: send COMMIT_RESPONSE; false: signal @notify_fd
 * @notify_fd:  Per-commit eventfd for async mode, -1 for sync
 *
 * Reserves the client's per-CRTC commit slot and appends it to the CRTC
 * queue.  If the queue is full, the commit completes immediately with
 * -EBUSY so the client never waits forever.
 */
void mpp_disp_server_batch_enqueue(struct mpp_disp_server *server,
				   struct mpp_disp_client *client,
				   int crtc_index, uint32_t seq_num,
				   uint16_t flags, bool mode_sync,
				   int notify_fd);

/* Shared with the doorbell error path in mpp_disp_server.c */
void mpp_disp_server_send_commit_response(int sock, uint32_t seq_num,
					  int32_t result);

/**
 * mpp_disp_server_batch_process_crtc - Process pending commits for one CRTC
 * @server:     Server context
 * @crtc_index: CRTC index
 *
 * Collects layers from clients queued on this CRTC, runs planner
 * allocation, and submits one atomic commit.  Clients are completed
 * from the flip event.
 */
int  mpp_disp_server_batch_process_crtc(struct mpp_disp_server *server, int crtc_index);

/**
 * mpp_disp_server_batch_flip_complete - Finish one CRTC's in-flight batch
 * @server:     Server context
 * @crtc_index: CRTC index
 * @token:      user_data echoed by the PAGE_FLIP event
 *
 * Drops the event if it does not match the outstanding batch.
 */
void mpp_disp_server_batch_flip_complete(struct mpp_disp_server *server,
					 int crtc_index, uint32_t token);

/**
 * mpp_disp_server_batch_dispatch - Handle line events on the DRM fd
 * @server: Server context
 *
 * Reads line and flip events from the DRM fd, dispatches by type, and
 * re-arms the next frame's line event via WAIT_LINE_EVENT IOCTL.
 */
void mpp_disp_server_batch_dispatch(struct mpp_disp_server *server);

/**
 * mpp_disp_server_batch_arm - Arm one line event for a CRTC
 * @server:     Server context
 * @crtc_index: CRTC index (0..num_crtcs-1)
 *
 * Calls DRM_IOCTL_ARTINCHIP_WAIT_LINE_EVENT to arm a single line event
 * for the given CRTC.  Non-blocking — returns immediately.
 */
void mpp_disp_server_batch_arm(struct mpp_disp_server *server, int crtc_index);

#endif /* __MPP_DISP_SERVER_BATCH_H__ */
