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
 * MPP Display - IPC Server Socket Interface
 */

#ifndef __MPP_DISP_SERVER_SOCKET_H__
#define __MPP_DISP_SERVER_SOCKET_H__

/**
 * mpp_disp_server_create_socket - Create and bind Unix domain socket
 * @path: Socket file path
 *
 * Return: Socket fd on success, negative errno on failure.
 */
int mpp_disp_server_create_socket(const char *path);

/**
 * mpp_disp_server_accept_client - Accept new client connection
 * @server_sock: Server socket fd
 *
 * Return: Client socket fd on success, negative errno on failure.
 */
int mpp_disp_server_accept_client(int server_sock);

/**
 * mpp_disp_server_close_client - Close client connection
 * @client_sock: Client socket fd
 */
void mpp_disp_server_close_client(int client_sock);

#endif /* __MPP_DISP_SERVER_SOCKET_H__ */
