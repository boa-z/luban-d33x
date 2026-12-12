/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Standalone network-stream player used by the WiFi page. Running the
 * player as its own process lets the UI stop playback by killing it:
 * tearing a stalled network stream down inside the Qt process blocks on
 * demuxer state changes for tens of seconds.
 *
 * The UI drives playback through a Unix socket:
 *   commands  "play\n", "pause\n", "seek <ms>\n", "volume <0-100>\n"
 *   status    "POS <ms> <duration-ms>\n" once per second while playing
 *
 * Usage: aic_stream_player <url> <x> <y> <width> <height> <ctrl-path>
 */

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "aic_player.h"

/* Updated from the player's event thread. */
static volatile long long g_position_us;
static long long g_duration_us;

static void handle_signal(int sig)
{
    (void)sig;
    /* Exit without the graceful teardown: aic_player_stop() can block for
     * tens of seconds on a stalled stream. */
    _exit(0);
}

static int handle_event(void *app_data, int event, int data1, int data2)
{
    (void)app_data;

    if (event == AIC_PLAYER_EVENT_PLAY_TIME) {
        g_position_us = ((long long)data1 << 32) |
                        (unsigned int)data2;
    }

    return 0;
}

static int start_control_server(const char *path)
{
    struct sockaddr_un addr;
    int fd;

    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;

    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, path, sizeof(addr.sun_path) - 1);
    unlink(path);

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 ||
        listen(fd, 1) < 0) {
        close(fd);
        unlink(path);
        return -1;
    }

    return fd;
}

static void send_status(int fd)
{
    char buf[64];
    int len;

    len = snprintf(buf, sizeof(buf), "POS %lld %lld\n",
                   g_position_us / 1000, g_duration_us / 1000);
    if (len > 0)
        send(fd, buf, (size_t)len, MSG_NOSIGNAL);
}

static long long monotonic_ms(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);

    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void handle_command(const char *line, struct aic_player *player)
{
    if (strncmp(line, "play", 4) == 0) {
        aic_player_play(player);
    } else if (strncmp(line, "pause", 5) == 0) {
        aic_player_pause(player);
    } else if (strncmp(line, "seek ", 5) == 0) {
        aic_player_seek(player, (u64)atoll(line + 5) * 1000);
    } else if (strncmp(line, "volume ", 7) == 0) {
        aic_player_set_volum(player, atoi(line + 7));
    }
}

int main(int argc, char **argv)
{
    struct aic_player *player = NULL;
    struct mpp_rect rect;
    struct av_media_info info;
    const char *ctrl_path;
    int server_fd;
    int client_fd = -1;
    char line[128];
    size_t line_len = 0;
    long long last_status = 0;

    if (argc < 7) {
        fprintf(stderr,
                "usage: %s <url> <x> <y> <width> <height> <ctrl-path>\n",
                argv[0]);
        return 1;
    }

    signal(SIGTERM, handle_signal);
    signal(SIGINT, handle_signal);

    ctrl_path = argv[6];
    server_fd = start_control_server(ctrl_path);
    if (server_fd < 0) {
        fprintf(stderr, "aic_stream_player: ctrl socket failed: %s\n",
                strerror(errno));
        return 1;
    }

    player = aic_player_create(argv[1]);
    if (!player) {
        fprintf(stderr, "aic_stream_player: create failed\n");
        goto err;
    }

    rect.x = atoi(argv[2]);
    rect.y = atoi(argv[3]);
    rect.width = atoi(argv[4]);
    rect.height = atoi(argv[5]);
    aic_player_set_disp_rect(player, &rect);
    aic_player_set_event_callback(player, NULL, handle_event);

    if (aic_player_prepare_sync(player) < 0) {
        fprintf(stderr, "aic_stream_player: prepare failed\n");
        goto err;
    }

    if (aic_player_start(player) < 0) {
        fprintf(stderr, "aic_stream_player: start failed\n");
        goto err;
    }

    if (aic_player_get_media_info(player, &info) == 0)
        g_duration_us = info.duration;

    aic_player_play(player);
    fprintf(stdout, "playing\n");
    fflush(stdout);

    last_status = monotonic_ms();

    while (1) {
        struct pollfd fds[2];
        long long now;

        /* poll() ignores entries with a negative fd, so both slots can
         * be filled unconditionally. */
        fds[0].fd = server_fd;
        fds[0].events = POLLIN;
        fds[0].revents = 0;
        fds[1].fd = client_fd;
        fds[1].events = POLLIN;
        fds[1].revents = 0;

        if (poll(fds, 2, client_fd >= 0 ? 200 : 1000) < 0 &&
            errno != EINTR)
            break;

        if (fds[0].revents & POLLIN) {
            int fd = accept(server_fd, NULL, NULL);

            if (fd >= 0) {
                if (client_fd >= 0)
                    close(client_fd);
                client_fd = fd;
                line_len = 0;
                last_status = monotonic_ms();
            }
        }

        if (client_fd >= 0 && (fds[1].revents & (POLLIN | POLLHUP))) {
            char buf[128];
            ssize_t n = recv(client_fd, buf, sizeof(buf), 0);

            if (n <= 0) {
                /* The UI closes the control socket to stop playback; exit
                 * immediately so an orphan never keeps the decoder and the
                 * display layer busy. */
                _exit(0);
            } else {
                for (ssize_t i = 0; i < n; i++) {
                    if (buf[i] == '\n') {
                        line[line_len] = '\0';
                        handle_command(line, player);
                        line_len = 0;
                    } else if (line_len < sizeof(line) - 1) {
                        line[line_len++] = buf[i];
                    }
                }
            }
        }

        /* Report the position about once a second. */
        now = monotonic_ms();
        if (client_fd >= 0 && now - last_status >= 1000) {
            last_status = now;
            send_status(client_fd);
        }
    }

    /* The loop only ends on an unexpected poll error; skip the blocking
     * teardown, as on the stop path. */
    _exit(1);

err:
    if (player)
        aic_player_destroy(player);
    close(server_fd);
    unlink(ctrl_path);

    return 1;
}
