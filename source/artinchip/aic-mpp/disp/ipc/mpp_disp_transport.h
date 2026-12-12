/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: Huahui Mai <huahui.mai@artinchip.com>
 */

#ifndef __MPP_DISP_IPC_TRANSPORT_H__
#define __MPP_DISP_IPC_TRANSPORT_H__

#include <stdint.h>
#include <stddef.h>

/**
 * DOC: overview
 *
 * MPP Display - IPC Transport Layer (Shared)
 *
 * Unified send/receive primitives for Unix Domain Socket communication.
 * Used by both client and server sides to avoid code duplication.
 */

struct mpp_disp_msg_header;

/**
 * mpp_disp_transport_send - Send message with optional file descriptors
 * @sock: Socket fd
 * @header: Message header
 * @payload: Message payload (can be NULL if payload_size is 0)
 * @payload_size: Payload size in bytes
 * @fds: Array of file descriptors to send (can be NULL)
 * @num_fds: Number of file descriptors
 *
 * Uses sendmsg() with SCM_RIGHTS to transfer file descriptors.
 * Allows NULL payload for messages that have no payload body
 * (e.g., CLIENT_UNREGISTER).
 *
 * Return: 0 on success, negative errno on failure.
 */
int mpp_disp_transport_send(int sock,
			  const struct mpp_disp_msg_header *header,
			  const void *payload, size_t payload_size,
			  const int *fds, int num_fds);

/**
 * mpp_disp_transport_recv_timeout - Receive message with optional file descriptors
 * @sock: Socket fd
 * @header: Output: message header
 * @buffer: Buffer to store payload
 * @buffer_size: Buffer size
 * @recv_fds: Array to receive fds (can be NULL)
 * @max_fds: Maximum number of fds to receive
 * @num_fds: Output: number of received fds (can be NULL)
 * @timeout_ms: Timeout in milliseconds, -1 for infinite wait
 *
 * Uses recvmsg() to receive message and extract file descriptors.
 * Returns -ECONNRESET if the peer disconnects.
 * Returns -ETIMEDOUT if no data arrives within @timeout_ms.
 *
 * Return: Payload size on success, negative errno on failure.
 */
int mpp_disp_transport_recv_timeout(int sock,
				   struct mpp_disp_msg_header *header,
				   void *buffer, size_t buffer_size,
				   int *recv_fds, int max_fds,
				   int *num_fds,
				   int timeout_ms);

/**
 * mpp_disp_transport_wait_readable - Poll fd for readability with timeout
 * @fd:         File descriptor (socket, eventfd, etc.)
 * @timeout_ms: Timeout in milliseconds, -1 for infinite wait
 *
 * Detects peer disconnect on sockets via POLLHUP/POLLERR.
 * Logs on timeout/error internally.
 *
 * Return: 0 if readable, -ETIMEDOUT, -ECONNRESET, or -errno.
 */
int mpp_disp_transport_wait_readable(int fd, int timeout_ms);

#endif /* __MPP_DISP_IPC_TRANSPORT_H__ */
