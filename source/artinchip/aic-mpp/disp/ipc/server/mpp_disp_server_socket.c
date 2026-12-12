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
#include <fcntl.h>

#include "mpp_disp_internal.h"
#include "mpp_disp_server_socket.h"

/**
 * DOC: overview
 *
 * MPP Display - IPC Server Socket Implementation
 *
 * Handles Unix Domain Socket lifecycle on the server side.
 * Message send/receive is delegated to the shared transport layer.
 */

int mpp_disp_server_create_socket(const char *path)
{
	struct sockaddr_un addr;
	int sock;
	int ret;

	if (!path) {
		DISP_ERR("Invalid socket path\n");
		return -EINVAL;
	}

	sock = socket(AF_UNIX, SOCK_SEQPACKET, 0);
	if (sock < 0) {
		DISP_ERR("Failed to create socket: %s\n", strerror(errno));
		return -errno;
	}

	/* Set non-blocking mode */
	ret = fcntl(sock, F_SETFL, O_NONBLOCK);
	if (ret < 0) {
		DISP_WARN("Failed to set non-blocking: %s\n", strerror(errno));
	}

	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	strncpy(addr.sun_path, path, sizeof(addr.sun_path) - 1);

	/* Remove existing socket file */
	unlink(path);

	ret = bind(sock, (struct sockaddr *)&addr, sizeof(addr));
	if (ret < 0) {
		DISP_ERR("Failed to bind socket to %s: %s\n", path, strerror(errno));
		close(sock);
		return -errno;
	}

	ret = listen(sock, 16);
	if (ret < 0) {
		DISP_ERR("Failed to listen on socket: %s\n", strerror(errno));
		close(sock);
		return -errno;
	}

	DISP_INFO("Unix socket created: %s (fd=%d)\n", path, sock);
	return sock;
}

int mpp_disp_server_accept_client(int server_sock)
{
	struct sockaddr_un client_addr;
	socklen_t addr_len = sizeof(client_addr);
	int client_sock;

	client_sock = accept(server_sock, (struct sockaddr *)&client_addr,
			     &addr_len);
	if (client_sock < 0) {
		if (errno == EAGAIN || errno == EWOULDBLOCK)
			return -EAGAIN;
		DISP_ERR("Failed to accept connection: %s\n", strerror(errno));
		return -errno;
	}

	return client_sock;
}

void mpp_disp_server_close_client(int client_sock)
{
	if (client_sock >= 0) {
		shutdown(client_sock, SHUT_RDWR);
		close(client_sock);
	}
}
