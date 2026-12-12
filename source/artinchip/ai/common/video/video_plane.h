// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#ifndef VIDEO_PLANE_H
#define VIDEO_PLANE_H

#include <stdint.h>

struct video_plane {
    int fd;
    int buf;
    uint32_t len;
    uint32_t handle;
    char *vaddr;
};

#endif
