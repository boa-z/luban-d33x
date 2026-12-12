/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  ZeQuan Liang <zequan.liang@artinchip.com>
 */

#ifndef LV_ARTVG_STROKE_EXPAND_H
#define LV_ARTVG_STROKE_EXPAND_H

#include "lvgl.h"
#include "lv_draw_artvg.h"

#if LV_USE_DRAW_ARTVG && LV_USE_DRAW_ARTVG_VECTOR

#include "src/draw/lv_draw_vector_private.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LV_ARTVG_STROKE_MAX_VERTS 16384

/**
 * Expand a stroked path into a fill outline using ThorVG stroke engine.
 * @param src         source path (M/L/Q/C/Z)
 * @param stroke_dsc  stroke parameters (width/cap/join/miter_limit/dash_pattern)
 * @param dst         output expanded path (M/L/C/Z + CLOSE), caller must init/deinit
 * @return true on success, false on failure (exceeds LV_ARTVG_STROKE_MAX_VERTS, etc.)
 */
bool lv_artvg_stroke_expand(const lv_vector_path_t *src,
                            const lv_vector_stroke_dsc_t *stroke_dsc,
                            lv_vector_path_t *dst);

#ifdef __cplusplus
}
#endif

#endif /* LV_USE_DRAW_ARTVG && LV_USE_DRAW_ARTVG_VECTOR */
#endif /* LV_ARTVG_STROKE_EXPAND_H */
