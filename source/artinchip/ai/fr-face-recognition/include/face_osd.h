// SPDX-License-Identifier: Apache-2.0
/* Copyright (C) 2026 ArtInChip Technology Co., Ltd. */
#ifndef FACE_OSD_H
#define FACE_OSD_H
#include <stdint.h>
#include "face_track.h"
void fr_draw_nv16_face_osd(uint8_t *y, uint8_t *uv, int width, int height,
                           const struct fr_track *track);
void fr_draw_nv16_fps_osd(uint8_t *y, uint8_t *uv, int width, int height,
                          float fps);
#endif
