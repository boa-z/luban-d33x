// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#define _POSIX_C_SOURCE 200809L
#include "face_control.h"
#include "fr_string.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#define FRCTL_INPUT_MAX (FR_CONTROL_LINE_MAX + 1U)
#define FRCTL_TIMEOUT_SECONDS 5

static int write_all(int fd, const char *data, size_t size)
{
    while (size > 0U) {
        ssize_t sent = write(fd, data, size);
        if (sent < 0 && errno == EINTR)
            continue;
        if (sent <= 0)
            return -1;
        data += sent;
        size -= (size_t)sent;
    }
    return 0;
}

static int read_stdin_line(char line[FRCTL_INPUT_MAX], size_t *length)
{
    size_t used = 0U;
    int complete = 0;

    while (!complete) {
        char byte;
        ssize_t got = read(STDIN_FILENO, &byte, 1U);
        if (got < 0 && errno == EINTR)
            continue;
        if (got <= 0)
            break;
        if (used >= FR_CONTROL_LINE_MAX)
            return -1;
        line[used++] = byte;
        if (byte == '\n')
            complete = 1;
    }
    if (!complete)
        return -1;
    *length = used;
    return 0;
}

static int proxy(const char *request, size_t request_size)
{
    int fd;
    struct sockaddr_un address;
    struct timeval timeout = {FRCTL_TIMEOUT_SECONDS, 0};
    char buffer[4096];
    int first = 1;
    int ok = 0;

    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0)
        return 3;
    memset(&address, 0, sizeof(address));
    address.sun_family = AF_UNIX;
    FR_COPY(address.sun_path, FR_CONTROL_SOCKET);
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    if (connect(fd, (struct sockaddr *)&address, sizeof(address)) < 0 ||
        write_all(fd, request, request_size) < 0) {
        close(fd);
        return 3;
    }
    if (shutdown(fd, SHUT_WR) < 0) {
        close(fd);
        return 4;
    }
    for (;;) {
        ssize_t got = read(fd, buffer, sizeof(buffer));
        if (got < 0 && errno == EINTR)
            continue;
        if (got < 0) {
            close(fd);
            return 4;
        }
        if (got == 0)
            break;
        if (first) {
            ok = got >= 3 && memcmp(buffer, "OK ", 3U) == 0;
            first = 0;
        }
        if (write_all(STDOUT_FILENO, buffer, (size_t)got) < 0) {
            close(fd);
            return 4;
        }
    }
    close(fd);
    return ok ? 0 : 1;
}

int main(int argc, char **argv)
{
    char request[FRCTL_INPUT_MAX];
    size_t length;
    int written;

    if (argc < 2)
        return 2;
    if (fr_strcmp(argv[1], "--stdin") == 0) {
        if (argc != 2 || read_stdin_line(request, &length) < 0)
            return 2;
        return proxy(request, length);
    }
    if (argc != 2)
        return 2;
    written = snprintf(request, sizeof(request), "%s\n", argv[1]);
    if (written < 0 || (size_t)written >= sizeof(request))
        return 2;
    return proxy(request, (size_t)written);
}
