/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  ZeQuan Liang <zequan.liang@artinchip.com>
 */

#include "lv_artvg_bitmap_font_cache.h"
#include "src/core/lv_global.h"

#if LV_USE_DRAW_ARTVG
#if LV_USE_DRAW_ARTVG_BITMAP_FONT_CACHE

#define font_draw_buf_handlers &(LV_GLOBAL_DEFAULT()->font_draw_buf_handlers)


static bool cache_create_cb(lv_artvg_bitmap_font_cache_item_t *item, void *user_data);
static void cache_free_cb(lv_artvg_bitmap_font_cache_item_t *item, void *user_data);
static lv_cache_compare_res_t cache_compare_cb(const lv_artvg_bitmap_font_cache_item_t *lhs,
                                               const lv_artvg_bitmap_font_cache_item_t *rhs);

void lv_artvg_bitmap_font_cache_init(lv_draw_artvg_unit_t *unit, uint32_t cache_cnt)
{
    LV_ASSERT_NULL(unit);
    LV_ASSERT(unit->bitmap_font_cache == NULL);
    LV_ASSERT(cache_cnt > 0);

    const lv_cache_ops_t ops = {
        .compare_cb = (lv_cache_compare_cb_t)cache_compare_cb,
        .create_cb = (lv_cache_create_cb_t)cache_create_cb,
        .free_cb = (lv_cache_free_cb_t)cache_free_cb,
    };

    unit->bitmap_font_cache = lv_cache_create(&lv_cache_class_lru_rb_count,
                                               sizeof(lv_artvg_bitmap_font_cache_item_t),
                                               cache_cnt, ops);
    lv_cache_set_name(unit->bitmap_font_cache, "ARTVG_BITMAP_FONT");
}

void lv_artvg_bitmap_font_cache_deinit(lv_draw_artvg_unit_t *unit)
{
    LV_ASSERT_NULL(unit);
    LV_ASSERT_NULL(unit->bitmap_font_cache);

    lv_cache_destroy(unit->bitmap_font_cache, NULL);
    unit->bitmap_font_cache = NULL;
}

lv_draw_buf_t *lv_artvg_bitmap_font_cache_get(lv_draw_artvg_unit_t *unit,
                                               const lv_font_glyph_dsc_t *g_dsc,
                                               lv_cache_entry_t **entry_out)
{
    LV_PROFILER_FONT_BEGIN;
    LV_ASSERT_NULL(unit);
    LV_ASSERT_NULL(g_dsc);

    uint32_t gid = g_dsc->gid.index;
    if (!gid) {
        LV_PROFILER_FONT_END;
        return NULL;
    }

    lv_artvg_bitmap_font_cache_item_t search_key = { 0 };
    search_key.g_dsc = *g_dsc;

    lv_cache_entry_t *cache_entry = lv_cache_acquire(unit->bitmap_font_cache, &search_key, NULL);

    if (cache_entry == NULL) {
        /* Check if the cache is full, flush and cleanup if needed */
        size_t free_size = lv_cache_get_free_size(unit->bitmap_font_cache, NULL);
        if (free_size == 0) {
            LV_LOG_INFO("bitmap font cache is full, flush and cleanup");
            artvg_flush(unit->vg);
            artvg_wait_finish(unit->vg);
#if !LV_USE_DRAW_ARTVG_SYNC
            lv_artvg_cache_cleanup_all(unit->resource_cache);
#endif
        }

        cache_entry = lv_cache_acquire_or_create(unit->bitmap_font_cache, &search_key, NULL);
        if (cache_entry == NULL) {
            LV_LOG_ERROR("bitmap font cache create failed");
            LV_PROFILER_FONT_END;
            return NULL;
        }
    }

    /* Return entry to caller for batch ID binding */
    if (entry_out) {
        *entry_out = cache_entry;
    }

    lv_artvg_bitmap_font_cache_item_t *cache_item = lv_cache_entry_get_data(cache_entry);

    LV_PROFILER_FONT_END;
    return cache_item->draw_buf;
}
/**********************
 *   STATIC FUNCTIONS
 **********************/

static bool cache_create_cb(lv_artvg_bitmap_font_cache_item_t *item, void *user_data)
{
    LV_UNUSED(user_data);
    LV_PROFILER_FONT_BEGIN;

    LV_LOG_TRACE("gid: %" LV_PRIu32 ", W%" LV_PRIu32 "xH%" LV_PRIu32,
                 item->g_dsc.gid.index, item->g_dsc.box_w, item->g_dsc.box_h);

    lv_draw_buf_t *draw_buf = lv_draw_buf_create_ex(font_draw_buf_handlers,
                                                     item->g_dsc.box_w,
                                                     item->g_dsc.box_h,
                                                     LV_COLOR_FORMAT_A8,
                                                     LV_STRIDE_AUTO);
    if (!draw_buf) {
        LV_LOG_ERROR("Failed to create draw buffer for bitmap font cache");
        LV_PROFILER_FONT_END;
        return false;
    }

    if (!lv_font_get_glyph_bitmap(&item->g_dsc, draw_buf)) {
        LV_LOG_WARN("Failed to get glyph bitmap for bitmap font cache");
        lv_draw_buf_destroy(draw_buf);
        LV_PROFILER_FONT_END;
        return false;
    }

    item->draw_buf = draw_buf;

    LV_PROFILER_FONT_END;
    return true;
}

static void cache_free_cb(lv_artvg_bitmap_font_cache_item_t *item, void *user_data)
{
    LV_UNUSED(user_data);
    LV_PROFILER_FONT_BEGIN;

    LV_LOG_TRACE("gid: %" LV_PRIu32 ", W%" LV_PRIu32 "xH%" LV_PRIu32,
                 item->g_dsc.gid.index, item->g_dsc.box_w, item->g_dsc.box_h);

    lv_draw_buf_destroy(item->draw_buf);
    item->draw_buf = NULL;

    LV_PROFILER_FONT_END;
}

static lv_cache_compare_res_t cache_compare_cb(const lv_artvg_bitmap_font_cache_item_t *lhs,
                                               const lv_artvg_bitmap_font_cache_item_t *rhs)
{
    /* Font pointers are unique, use them for primary comparison */
    if (lhs->g_dsc.resolved_font != rhs->g_dsc.resolved_font) {
        return lhs->g_dsc.resolved_font > rhs->g_dsc.resolved_font ? 1 : -1;
    }

    if (lhs->g_dsc.gid.index != rhs->g_dsc.gid.index) {
        return lhs->g_dsc.gid.index > rhs->g_dsc.gid.index ? 1 : -1;
    }

    return 0;
}

#endif /* LV_USE_DRAW_ARTVG_BITMAP_FONT_CACHE */
#endif /* LV_USE_DRAW_ARTVG */
