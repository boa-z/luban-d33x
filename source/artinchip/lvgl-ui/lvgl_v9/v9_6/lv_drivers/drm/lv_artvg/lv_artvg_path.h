/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  ZeQuan Liang <zequan.liang@artinchip.com>
 */

#ifndef LV_ARTVG_PATH_H
#define LV_ARTVG_PATH_H

#ifdef __cplusplus
extern "C" {
#endif

#include "lv_draw_artvg.h"

/* Forward declarations */
struct _lv_draw_artvg_unit_t;
typedef struct _lv_draw_artvg_unit_t lv_draw_artvg_unit_t;

#if LV_USE_DRAW_ARTVG

typedef struct _lv_artvg_path_t {
    artvg_path_t *path;
    artvg_t *vg;
} lv_artvg_path_t;

lv_artvg_path_t *lv_artvg_path_create(artvg_t *vg);
void lv_artvg_path_destroy(lv_artvg_path_t *lpath);

void lv_artvg_path_move_to(lv_artvg_path_t *lpath, float x, float y);
void lv_artvg_path_line_to(lv_artvg_path_t *lpath, float x, float y);
void lv_artvg_path_quad_to(lv_artvg_path_t *lpath, float cx, float cy, float x, float y);
void lv_artvg_path_cubic_to(lv_artvg_path_t *lpath,
                            float c0x, float c0y,
                            float c1x, float c1y,
                            float x, float y);

void lv_artvg_path_append_rect(lv_artvg_path_t *lpath,
                               float x, float y,
                               float w, float h,
                               float r);

void lv_artvg_path_append_circle(lv_artvg_path_t *lpath,
                                 float cx, float cy,
                                 float rx, float ry);

void lv_artvg_path_append_arc_right_angle(lv_artvg_path_t *lpath,
                                          float start_x, float start_y,
                                          float center_x, float center_y,
                                          float end_x, float end_y);

void lv_artvg_path_append_arc(lv_artvg_path_t *lpath,
                              float cx, float cy,
                              float radius,
                              float start_angle,
                              float sweep,
                              bool pie);

void lv_artvg_path_finish(lv_artvg_path_t *lpath);

#endif /* LV_USE_DRAW_ARTVG */

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* LV_ARTVG_PATH_H */
