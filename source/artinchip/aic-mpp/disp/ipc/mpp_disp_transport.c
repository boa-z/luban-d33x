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
#include <errno.h>
#include <sys/socket.h>
#include <poll.h>

#include "mpp_disp_internal.h"
#include "mpp_disp_protocol.h"
#include "mpp_disp_transport.h"

/**
 * DOC: overview
 *
 * MPP Display - IPC Transport Layer Implementation (Shared)
 *
 * Unified send/receive primitives for Unix Domain Socket communication
 * using SOCK_SEQPACKET + SCM_RIGHTS for zero-copy DMA-BUF FD passing.
 */

int mpp_disp_transport_send(int sock,
			  const struct mpp_disp_msg_header *header,
			  const void *payload, size_t payload_size,
			  const int *fds, int num_fds)
{
	char ctrl_buf[CMSG_SPACE(sizeof(int) * (num_fds > 0 ? num_fds : 1))];
	struct iovec iov[2];
	struct msghdr msg;
	int total_size;
	int ret;

	if (!header)
		return -EINVAL;

	/* payload can be NULL if payload_size is 0 (e.g., UNREGISTER) */
	if (!payload && payload_size > 0)
		return -EINVAL;

	/* Prepare iovec for header and payload */
	iov[0].iov_base = (void *)header;
	iov[0].iov_len = sizeof(*header);
	iov[1].iov_base = (void *)payload;
	iov[1].iov_len = payload_size;

	total_size = sizeof(*header) + payload_size;

	/* Setup message */
	memset(&msg, 0, sizeof(msg));
	msg.msg_iov = iov;
	msg.msg_iovlen = payload_size > 0 ? 2 : 1;

	/* Attach file descriptors if provided */
	if (fds && num_fds > 0) {
		msg.msg_control = ctrl_buf;
		msg.msg_controllen = sizeof(ctrl_buf);

		struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg);
		cmsg->cmsg_level = SOL_SOCKET;
		cmsg->cmsg_type = SCM_RIGHTS;
		cmsg->cmsg_len = CMSG_LEN(sizeof(int) * num_fds);
		memcpy(CMSG_DATA(cmsg), fds, sizeof(int) * num_fds);
	}

	/* Send message */
	ret = sendmsg(sock, &msg, 0);
	if (ret < 0) {
		DISP_ERR("sendmsg failed: %s\n", strerror(errno));
		return -errno;
	}

	if (ret != total_size)
		DISP_TRACE("Partial send: expected %d, sent %d\n", total_size, ret);

	DISP_DBG("Sent message: type=%u, seq=%u, size=%d, fds=%d\n",
	       header->type, header->seq_num, ret, num_fds);

	return 0;
}

int mpp_disp_transport_wait_readable(int fd, int timeout_ms)
{
	struct pollfd pfd = { .fd = fd, .events = POLLIN };
	int ret;

	ret = poll(&pfd, 1, timeout_ms);
	if (ret == 0) {
		DISP_ERR("fd %d poll timed out after %d ms\n", fd, timeout_ms);
		return -ETIMEDOUT;
	}
	if (ret < 0) {
		DISP_ERR("fd %d poll error: %s\n", fd, strerror(errno));
		return -errno;
	}
	if (pfd.revents & (POLLHUP | POLLERR)) {
		DISP_WARN("fd %d peer disconnected (revents=0x%x)\n", fd, pfd.revents);
		return -ECONNRESET;
	}
	return 0;
}

/**
 * _extract_fds_from_msg - Extract SCM_RIGHTS file descriptors from msghdr
 * @msg: Message header from recvmsg()
 * @recv_fds: Output array for received FDs
 * @max_fds: Maximum number of FDs to extract
 *
 * Return: Number of FDs extracted, 0 if none.
 */
static int _extract_fds_from_msg(struct msghdr *msg, int *recv_fds, int max_fds)
{
	int fd_count = 0;

	if (!msg->msg_controllen)
		return 0;

	for (struct cmsghdr *cmsg = CMSG_FIRSTHDR(msg); cmsg;
	     cmsg = CMSG_NXTHDR(msg, cmsg)) {
		if (cmsg->cmsg_level == SOL_SOCKET &&
		    cmsg->cmsg_type == SCM_RIGHTS) {
			fd_count = (cmsg->cmsg_len - CMSG_LEN(0)) / sizeof(int);
			if (fd_count > max_fds)
				fd_count = max_fds;
			memcpy(recv_fds, CMSG_DATA(cmsg), sizeof(int) * fd_count);
			break;
		}
	}

	return fd_count;
}

int mpp_disp_transport_recv_timeout(int sock,
				  struct mpp_disp_msg_header *header,
				  void *buffer, size_t buffer_size,
				  int *recv_fds, int max_fds,
				  int *num_fds,
				  int timeout_ms)
{
	char ctrl_buf[CMSG_SPACE(sizeof(int) * (max_fds > 0 ? max_fds : 1))];
	struct iovec iov[2];
	struct msghdr msg;
	int fd_count = 0;
	int ret;

	if (!header || !buffer)
		return -EINVAL;

	ret = mpp_disp_transport_wait_readable(sock, timeout_ms);
	if (ret < 0)
		return ret;

	iov[0].iov_base = header;
	iov[0].iov_len = sizeof(*header);
	iov[1].iov_base = buffer;
	iov[1].iov_len = buffer_size;

	memset(&msg, 0, sizeof(msg));
	msg.msg_iov = iov;
	msg.msg_iovlen = (buffer_size > 0) ? 2 : 1;

	if (recv_fds && max_fds > 0) {
		msg.msg_control = ctrl_buf;
		msg.msg_controllen = sizeof(ctrl_buf);
	}

	ret = recvmsg(sock, &msg, 0);
	if (ret < 0) {
		if (errno == EAGAIN || errno == EWOULDBLOCK)
			return -EAGAIN;
		DISP_ERR("recvmsg failed: %s\n", strerror(errno));
		return -errno;
	}

	if (ret == 0) {
		DISP_WARN("Peer disconnected on fd=%d\n", sock);
		return -ECONNRESET;
	}

	if ((size_t)ret < sizeof(*header)) {
		DISP_ERR("Incomplete message: received %d bytes\n", ret);
		return -EPROTO;
	}

	if (header->magic != MPP_DISP_MSG_MAGIC) {
		DISP_ERR("Invalid magic number: 0x%08X\n", header->magic);
		return -EPROTO;
	}

	if (recv_fds)
		fd_count = _extract_fds_from_msg(&msg, recv_fds, max_fds);

	if (num_fds)
		*num_fds = fd_count;

	DISP_DBG("Received message: type=%u, seq=%u, payload=%u, fds=%d\n",
	       header->type, header->seq_num, header->payload_size, fd_count);

	return header->payload_size;
}
