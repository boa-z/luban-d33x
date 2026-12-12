/*
 * Copyright (C) 2026, ArtInChip Technology Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Huahui Mai <huahui.mai@artinchip.com>
 */

#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#include "lvgl.h"
#include "aic_screen_ctl.h"

#ifdef LV_AIC_SCREEN_CTL

/* ========================================================================== */
/* ESD Monitor — ping-pong state machine                                      */
/*                                                                             */
/*  Tick  N  : write(DSI_DCS_CMD_STR) → trigger DSI read, switch to READ state */
/*  Tick N+1: read() → compare; if abnormal, trigger reset; back to TRIGGER   */
/* ========================================================================== */

enum {
    ESD_STATE_TRIGGER,
    ESD_STATE_READ,
};

static int sysfs_write(const char *path, const char *str)
{
    int fd = open(path, O_WRONLY);
    if (fd < 0)
        return -1;

    ssize_t len = strlen(str);
    ssize_t ret = write(fd, str, len);
    close(fd);

    return (ret == len) ? 0 : -1;
}

static int sysfs_read_int(const char *path, long *val)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return -1;

    char buf[32] = {0};
    ssize_t ret = read(fd, buf, sizeof(buf) - 1);
    close(fd);

    if (ret <= 0)
        return -1;

    *val = strtol(buf, NULL, 10);
    return 0;
}

/*
 * Read multiple space-separated integers from a sysfs node.
 * Driver side should format values as: "val0 val1 val2 ...\n"
 *
 * @path   sysfs node path
 * @vals   output array
 * @max_n  max entries of @vals
 * @return number of parsed values on success, -1 on error
 *
 * Example:
 *   driver:  sprintf(buf, "%d %d %d\n", 156, 3, 255)
 *   userspace: sysfs_read_ints(path, vals, 3) → vals = {156, 3, 255}, returns 3
 */
static int __attribute__((unused))
sysfs_read_ints(const char *path, long *vals, int max_n)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return -1;

    char buf[128] = {0};
    ssize_t ret = read(fd, buf, sizeof(buf) - 1);
    close(fd);

    if (ret <= 0)
        return -1;

    char *p = buf;
    int n = 0;

    while (n < max_n && *p) {
        vals[n++] = strtol(p, &p, 0);
    }

    return n;
}

static void screen_monitor_cb(lv_timer_t *timer)
{
    static int state = ESD_STATE_TRIGGER;
    long val = 0;

    switch (state) {

    case ESD_STATE_TRIGGER:
        if (sysfs_write(DSI_READ_PATH, DSI_DCS_CMD_STR) == 0)
            state = ESD_STATE_READ;
        break;

    case ESD_STATE_READ:
        if (sysfs_read_int(DSI_READ_PATH, &val) != 0)
            break;

        if (val != DSI_EXPECTED_VAL) {
            LV_LOG_WARN("ESD: abnormal %ld (expected %d), reset", val, DSI_EXPECTED_VAL);
            sysfs_write(DISP_RESET_PATH, "1\n");
        }
        state = ESD_STATE_TRIGGER;
        break;
    }
}

/* ========================================================================== */
/* Initialization                                                             */
/* ========================================================================== */
void screen_ctl_init(void)
{
    printf("Screen Ctl Initialization\n");
    lv_timer_create(screen_monitor_cb, ESD_CHECK_PERIOD_MS, NULL);
}

#else /* !LV_AIC_SCREEN_CTL */

void screen_ctl_init(void) {}

#endif /* LV_AIC_SCREEN_CTL */
