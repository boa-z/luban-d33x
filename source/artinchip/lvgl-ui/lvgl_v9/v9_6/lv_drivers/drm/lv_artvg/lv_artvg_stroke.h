/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef LV_ARTVG_STROKE_H
#define LV_ARTVG_STROKE_H

#ifdef __cplusplus
extern "C" {
#endif

#include "lv_draw_artvg.h"
#if LV_USE_DRAW_ARTVG

#define LV_ARTVG_STROKE_CACHE_CNT 20

typedef struct _lv_draw_artvg_unit_t lv_draw_artvg_unit_t;

void lv_artvg_stroke_init(lv_draw_artvg_unit_t *unit, uint32_t cache_cnt);
void lv_artvg_stroke_deinit(lv_draw_artvg_unit_t *unit);

typedef struct _lv_cache_t lv_cache_t;
typedef struct _lv_cache_entry_t lv_cache_entry_t;

lv_cache_entry_t *lv_artvg_stroke_get(lv_draw_artvg_unit_t *unit,
                                       const lv_vector_path_t *path,
                                       const lv_vector_stroke_dsc_t *dsc);

lv_artvg_path_t *lv_artvg_stroke_get_path(lv_cache_entry_t *entry);

void lv_artvg_stroke_get_bounds(lv_cache_entry_t *entry,
                                 float *min_x, float *min_y,
                                 float *max_x, float *max_y);

void lv_artvg_stroke_drop(lv_draw_artvg_unit_t *unit,
                           lv_cache_entry_t *entry);

#endif

#ifdef __cplusplus
}
#endif
#endif /* LV_ARTVG_STROKE_H */
