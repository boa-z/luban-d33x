// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#ifndef FACE_ARTVG_H
#define FACE_ARTVG_H

#include <stdint.h>

struct video_plane;

int fr_artvg_init(int source_width, int source_height);
void fr_artvg_destroy(void);
int fr_artvg_resize_nv16(int slot, const struct video_plane *planes);
int fr_artvg_read_bgr_nchw(int slot, float *output);

#endif
