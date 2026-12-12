/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  ZeQuan Liang <zequan.liang@artinchip.com>
 */

#include "lv_artvg_stroke.h"

#if LV_USE_DRAW_ARTVG && LV_USE_DRAW_ARTVG_STROKE_CACHE

#include "lv_artvg_cache.h"
#include "lv_artvg_path.h"
#include "lv_artvg_stroke_expand.h"
#include "src/draw/lv_draw_vector_private.h"
#include "src/misc/cache/lv_cache.h"
#include "src/misc/cache/lv_cache_entry_private.h"
#include "src/misc/cache/class/lv_cache_lru_rb.h"

#include <float.h>

/**********************
 *      TYPEDEFS
 **********************/

/* Two-section pattern: lv section (search key, shallow copy), vg section (deep copy, owned) */
typedef enum {
    ARTVG_STROKE_SRC_LV,
    ARTVG_STROKE_SRC_VG
} artvg_stroke_src_t;

typedef struct {
    artvg_stroke_src_t src_type;

    struct {
        /* Stroke params (for comparison) */
        float width;
        lv_vector_stroke_cap_t cap;
        lv_vector_stroke_join_t join;
        uint16_t miter_limit;

        /* Path data -- used as search key (shallow copy from stack) */
        lv_array_t ops;
        lv_array_t points;
        lv_array_t dash_pattern;
    } lv;

    struct {
        /* GPU path -- deep copied and uploaded */
        lv_artvg_path_t *path;

        /* Cached expand-path bounds (without matrix) */
        float min_x, min_y, max_x, max_y;

        /* Deep-copied arrays (owned by cache entry) */
        lv_array_t ops;
        lv_array_t points;
        lv_array_t dash_pattern;
    } vg;
} artvg_stroke_item_t;

/**********************
 *  STATIC PROTOTYPES
 **********************/

#if !LV_USE_DRAW_ARTVG_SYNC
static void stroke_release_cb(void *ptr, void *user_data);
#endif
static bool stroke_create_cb(artvg_stroke_item_t *item, void *user_data);
static void stroke_free_cb(artvg_stroke_item_t *item, void *user_data);
static lv_cache_compare_res_t stroke_compare_cb(const artvg_stroke_item_t *lhs,
                                                  const artvg_stroke_item_t *rhs);
static lv_cache_compare_res_t dash_compare(const artvg_stroke_item_t *lhs,
                                             const artvg_stroke_item_t *rhs);
static lv_cache_compare_res_t ops_compare(const artvg_stroke_item_t *lhs,
                                            const artvg_stroke_item_t *rhs);
static lv_cache_compare_res_t points_compare(const artvg_stroke_item_t *lhs,
                                               const artvg_stroke_item_t *rhs);

/**********************
 *   GLOBAL FUNCTIONS
 **********************/

void lv_artvg_stroke_init(lv_draw_artvg_unit_t *unit, uint32_t cache_cnt)
{
    const lv_cache_ops_t ops = {
        .compare_cb = (lv_cache_compare_cb_t)stroke_compare_cb,
        .create_cb = (lv_cache_create_cb_t)stroke_create_cb,
        .free_cb = (lv_cache_free_cb_t)stroke_free_cb,
    };

    unit->stroke_cache = lv_cache_create(&lv_cache_class_lru_rb_count,
                                         sizeof(artvg_stroke_item_t),
                                         cache_cnt, ops);
    lv_cache_set_name(unit->stroke_cache, "ARTVG_STROKE");
}

void lv_artvg_stroke_deinit(lv_draw_artvg_unit_t *unit)
{
    if(unit->stroke_cache) {
        lv_cache_destroy(unit->stroke_cache, unit);
        unit->stroke_cache = NULL;
    }
}

lv_cache_entry_t *lv_artvg_stroke_get(lv_draw_artvg_unit_t *unit,
                                       const lv_vector_path_t *path,
                                       const lv_vector_stroke_dsc_t *dsc)
{
    if(!unit || !path || !dsc)
        return NULL;

    /* Build search key (shallow copy -- point directly to stack arrays) */
    artvg_stroke_item_t search_key;
    lv_memzero(&search_key, sizeof(search_key));
    search_key.lv.width = dsc->width;
    search_key.lv.cap = dsc->cap;
    search_key.lv.join = dsc->join;
    search_key.lv.miter_limit = dsc->miter_limit;
    search_key.lv.ops = path->ops;
    search_key.lv.points = path->points;
    search_key.lv.dash_pattern = dsc->dash_pattern;

    /* Try to acquire existing entry */
    lv_cache_entry_t *entry = lv_cache_acquire(unit->stroke_cache, &search_key, NULL);
    if(entry)
        return entry;

    /* Cache full: flush GPU and cleanup deferred resources to free ref counts */
    if(lv_cache_get_free_size(unit->stroke_cache, NULL) == 0) {
        artvg_flush(unit->vg);
        artvg_wait_finish(unit->vg);
#if !LV_USE_DRAW_ARTVG_SYNC
        lv_artvg_cache_cleanup_all(unit->resource_cache);
#endif
    }

    /* Not found, create new entry */
    entry = lv_cache_acquire_or_create(unit->stroke_cache, &search_key, unit);
    if(entry == NULL) {
        LV_LOG_ERROR("stroke cache creating failed");
        return NULL;
    }

    return entry;
}

lv_artvg_path_t *lv_artvg_stroke_get_path(lv_cache_entry_t *entry)
{
    if(!entry)
        return NULL;
    artvg_stroke_item_t *item = (artvg_stroke_item_t *)lv_cache_entry_get_data(entry);
    return item->vg.path;
}

void lv_artvg_stroke_get_bounds(lv_cache_entry_t *entry,
                                 float *min_x, float *min_y,
                                 float *max_x, float *max_y)
{
    if(!entry) {
        if(min_x) *min_x = 0;
        if(min_y) *min_y = 0;
        if(max_x) *max_x = 0;
        if(max_y) *max_y = 0;
        return;
    }
    artvg_stroke_item_t *item = (artvg_stroke_item_t *)lv_cache_entry_get_data(entry);
    if(min_x) *min_x = item->vg.min_x;
    if(min_y) *min_y = item->vg.min_y;
    if(max_x) *max_x = item->vg.max_x;
    if(max_y) *max_y = item->vg.max_y;
}

void lv_artvg_stroke_drop(lv_draw_artvg_unit_t *unit,
                           lv_cache_entry_t *entry)
{
    if(!unit || !entry)
        return;

    artvg_stroke_item_t *item = lv_cache_entry_get_data(entry);
    if(item->src_type == ARTVG_STROKE_SRC_VG && item->vg.path) {
#if !LV_USE_DRAW_ARTVG_SYNC
        uint32_t batch_id;
        artvg_get_flush_batch(unit->vg, &batch_id);
        lv_artvg_cache_add(unit->resource_cache, entry, batch_id,
                           stroke_release_cb, unit->stroke_cache);
        return;
#else
        artvg_wait_finish(unit->vg);
#endif
    }

    lv_cache_release(unit->stroke_cache, entry, NULL);
}

/**********************
 *   STATIC FUNCTIONS
 **********************/

#if !LV_USE_DRAW_ARTVG_SYNC
static void stroke_release_cb(void *ptr, void *user_data)
{
    lv_cache_entry_t *entry = (lv_cache_entry_t *)ptr;
    lv_cache_t *cache = (lv_cache_t *)user_data;
    lv_cache_release(cache, entry, NULL);
}
#endif

static bool stroke_create_cb(artvg_stroke_item_t *item, void *user_data)
{
    lv_draw_artvg_unit_t *u = (lv_draw_artvg_unit_t *)user_data;

    /* 1. Deep copy arrays from lv section to vg section */
    lv_array_copy(&item->vg.ops, &item->lv.ops);
    lv_array_copy(&item->vg.points, &item->lv.points);
    lv_array_copy(&item->vg.dash_pattern, &item->lv.dash_pattern);
    item->src_type = ARTVG_STROKE_SRC_VG;

    /* 2. Build source path from vg arrays */
    lv_vector_path_t src_path;
    lv_memzero(&src_path, sizeof(src_path));
    src_path.ops = item->vg.ops;
    src_path.points = item->vg.points;

    /* 3. Build stroke descriptor */
    lv_vector_stroke_dsc_t dsc;
    lv_memzero(&dsc, sizeof(dsc));
    dsc.width = item->lv.width;
    dsc.cap = item->lv.cap;
    dsc.join = item->lv.join;
    dsc.miter_limit = item->lv.miter_limit;
    dsc.dash_pattern = item->vg.dash_pattern;
    dsc.opa = LV_OPA_COVER;

    /* 4. Stroke expand */
    lv_vector_path_t expanded;
    lv_memzero(&expanded, sizeof(expanded));
    lv_array_init(&expanded.ops, 8, sizeof(lv_vector_path_op_t));
    lv_array_init(&expanded.points, 8, sizeof(lv_fpoint_t));

    if(!lv_artvg_stroke_expand(&src_path, &dsc, &expanded))
        goto fail_expand;

    if(lv_array_size(&expanded.ops) == 0)
        goto fail_expand;

    /* 5. Compute bounds from expanded path */
    {
        const lv_fpoint_t *pt = lv_array_front(&expanded.points);
        uint32_t n = lv_array_size(&expanded.points);
        float sx = FLT_MAX, sy = FLT_MAX, lx = -FLT_MAX, ly = -FLT_MAX;
        for(uint32_t i = 0; i < n; i++) {
            if(pt[i].x < sx) sx = pt[i].x;
            if(pt[i].y < sy) sy = pt[i].y;
            if(pt[i].x > lx) lx = pt[i].x;
            if(pt[i].y > ly) ly = pt[i].y;
        }
        item->vg.min_x = sx;
        item->vg.min_y = sy;
        item->vg.max_x = lx;
        item->vg.max_y = ly;
    }

    /* 6. Upload to GPU */
    item->vg.path = lv_artvg_path_create(u->vg);
    if(!item->vg.path)
        goto fail_path;

    {
        const lv_vector_path_op_t *ops = lv_array_front(&expanded.ops);
        const lv_fpoint_t *point = lv_array_front(&expanded.points);
        uint32_t op_size = lv_array_size(&expanded.ops);
        uint32_t pidx = 0;
        float first_x = 0, first_y = 0;
        bool has_first = false;

        for(uint32_t i = 0; i < op_size; i++) {
            switch(ops[i]) {
            case LV_VECTOR_PATH_OP_MOVE_TO:
                first_x = point[pidx].x;
                first_y = point[pidx].y;
                has_first = true;
                lv_artvg_path_move_to(item->vg.path, point[pidx].x, point[pidx].y);
                pidx += 1;
                break;
            case LV_VECTOR_PATH_OP_LINE_TO:
                lv_artvg_path_line_to(item->vg.path, point[pidx].x, point[pidx].y);
                pidx += 1;
                break;
            case LV_VECTOR_PATH_OP_QUAD_TO:
                lv_artvg_path_quad_to(item->vg.path,
                                      point[pidx].x, point[pidx].y,
                                      point[pidx + 1].x, point[pidx + 1].y);
                pidx += 2;
                break;
            case LV_VECTOR_PATH_OP_CUBIC_TO:
                lv_artvg_path_cubic_to(item->vg.path,
                                       point[pidx].x, point[pidx].y,
                                       point[pidx + 1].x, point[pidx + 1].y,
                                       point[pidx + 2].x, point[pidx + 2].y);
                pidx += 3;
                break;
            case LV_VECTOR_PATH_OP_CLOSE:
                if(has_first)
                    lv_artvg_path_line_to(item->vg.path, first_x, first_y);
                break;
            default:
                break;
            }
        }

        lv_artvg_path_finish(item->vg.path);
    }

    /* 7. Cleanup expanded path */
    lv_array_deinit(&expanded.ops);
    lv_array_deinit(&expanded.points);
    return true;

fail_path:
    lv_array_deinit(&expanded.ops);
    lv_array_deinit(&expanded.points);
fail_expand:
    lv_array_deinit(&expanded.ops);
    lv_array_deinit(&expanded.points);
    return false;
}

static void stroke_free_cb(artvg_stroke_item_t *item, void *user_data)
{
    LV_UNUSED(user_data);
    if(item->src_type != ARTVG_STROKE_SRC_VG)
        return;

    if(item->vg.path) {
        lv_artvg_path_destroy(item->vg.path);
        item->vg.path = NULL;
    }

    lv_array_deinit(&item->vg.ops);
    lv_array_deinit(&item->vg.points);
    lv_array_deinit(&item->vg.dash_pattern);

    item->src_type = ARTVG_STROKE_SRC_LV;
}

static lv_cache_compare_res_t dash_compare(const artvg_stroke_item_t *lhs,
                                             const artvg_stroke_item_t *rhs)
{
    const lv_array_t *l = (lhs->src_type == ARTVG_STROKE_SRC_VG)
                          ? &lhs->vg.dash_pattern : &lhs->lv.dash_pattern;
    const lv_array_t *r = (rhs->src_type == ARTVG_STROKE_SRC_VG)
                          ? &rhs->vg.dash_pattern : &rhs->lv.dash_pattern;

    uint32_t lsize = lv_array_size(l);
    uint32_t rsize = lv_array_size(r);
    if(lsize != rsize) return lsize > rsize ? 1 : -1;
    if(lsize == 0) return 0;

    int cmp = lv_memcmp(lv_array_front(l), lv_array_front(r),
                        lsize * sizeof(float));
    if(cmp != 0) return cmp > 0 ? 1 : -1;
    return 0;
}

static lv_cache_compare_res_t ops_compare(const artvg_stroke_item_t *lhs,
                                            const artvg_stroke_item_t *rhs)
{
    const lv_array_t *l = (lhs->src_type == ARTVG_STROKE_SRC_VG)
                          ? &lhs->vg.ops : &lhs->lv.ops;
    const lv_array_t *r = (rhs->src_type == ARTVG_STROKE_SRC_VG)
                          ? &rhs->vg.ops : &rhs->lv.ops;

    uint32_t lsize = lv_array_size(l);
    uint32_t rsize = lv_array_size(r);
    if(lsize != rsize) return lsize > rsize ? 1 : -1;
    if(lsize == 0) return 0;

    int cmp = lv_memcmp(lv_array_front(l), lv_array_front(r),
                        lsize * sizeof(lv_vector_path_op_t));
    if(cmp != 0) return cmp > 0 ? 1 : -1;
    return 0;
}

static lv_cache_compare_res_t points_compare(const artvg_stroke_item_t *lhs,
                                               const artvg_stroke_item_t *rhs)
{
    const lv_array_t *l = (lhs->src_type == ARTVG_STROKE_SRC_VG)
                          ? &lhs->vg.points : &lhs->lv.points;
    const lv_array_t *r = (rhs->src_type == ARTVG_STROKE_SRC_VG)
                          ? &rhs->vg.points : &rhs->lv.points;

    uint32_t lsize = lv_array_size(l);
    uint32_t rsize = lv_array_size(r);
    if(lsize != rsize) return lsize > rsize ? 1 : -1;
    if(lsize == 0) return 0;

    int cmp = lv_memcmp(lv_array_front(l), lv_array_front(r),
                        lsize * sizeof(lv_fpoint_t));
    if(cmp != 0) return cmp > 0 ? 1 : -1;
    return 0;
}

static lv_cache_compare_res_t stroke_compare_cb(const artvg_stroke_item_t *lhs,
                                                  const artvg_stroke_item_t *rhs)
{
    /* Priority chain: width -> cap -> join -> miter_limit -> dash_pattern -> ops -> points */
    if(lhs->lv.width != rhs->lv.width)
        return lhs->lv.width > rhs->lv.width ? 1 : -1;
    if(lhs->lv.cap != rhs->lv.cap)
        return lhs->lv.cap > rhs->lv.cap ? 1 : -1;
    if(lhs->lv.join != rhs->lv.join)
        return lhs->lv.join > rhs->lv.join ? 1 : -1;
    if(lhs->lv.miter_limit != rhs->lv.miter_limit)
        return lhs->lv.miter_limit > rhs->lv.miter_limit ? 1 : -1;

    lv_cache_compare_res_t res = dash_compare(lhs, rhs);
    if(res != 0) return res;
    res = ops_compare(lhs, rhs);
    if(res != 0) return res;
    return points_compare(lhs, rhs);
}

#endif /* LV_USE_DRAW_ARTVG && LV_USE_DRAW_ARTVG_STROKE_CACHE */
