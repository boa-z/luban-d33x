/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  ZeQuan Liang <zequan.liang@artinchip.com>
 */

#ifndef LV_ARTVG_BITMAP_FONT_CACHE_H
#define LV_ARTVG_BITMAP_FONT_CACHE_H

#ifdef __cplusplus
extern "C" {
#endif

#include "lv_draw_artvg.h"

#if LV_USE_DRAW_ARTVG
#if LV_USE_DRAW_ARTVG_BITMAP_FONT_CACHE

/* Forward declaration to avoid circular include dependency */
typedef struct _lv_draw_artvg_unit_t lv_draw_artvg_unit_t;

#ifndef LV_ARTVG_BITMAP_FONT_CACHE_CNT
#define LV_ARTVG_BITMAP_FONT_CACHE_CNT 64
#endif

typedef struct {
    /* key */
    lv_font_glyph_dsc_t g_dsc;

    /* value */
    lv_draw_buf_t *draw_buf;
} lv_artvg_bitmap_font_cache_item_t;

void lv_artvg_bitmap_font_cache_init(lv_draw_artvg_unit_t *unit, uint32_t cache_cnt);

void lv_artvg_bitmap_font_cache_deinit(lv_draw_artvg_unit_t *unit);

lv_draw_buf_t *lv_artvg_bitmap_font_cache_get(lv_draw_artvg_unit_t *unit,
                                               const lv_font_glyph_dsc_t *g_dsc,
                                               lv_cache_entry_t **entry_out);

void lv_artvg_font_cache_release_cb(void *ptr, void *user_data);

#endif /* LV_USE_DRAW_ARTVG_BITMAP_FONT_CACHE */
#endif /* LV_USE_DRAW_ARTVG */

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* LV_ARTVG_BITMAP_FONT_CACHE_H */
