/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  ZeQuan Liang <zequan.liang@artinchip.com>
 */

#include "lv_draw_artvg.h"
#include "lv_artvg_stroke_expand.h"
#include "src/draw/lv_draw_vector_private.h"
#include "src/draw/lv_draw_image_private.h"
#include "src/image/lv_image_decoder_private.h"
#include "src/misc/lv_area_private.h"
#include <math.h>
#include <float.h>

#if !LV_USE_DRAW_ARTVG_SYNC
#include "lv_artvg_cache.h"
#endif

#include "lv_artvg_path.h"
#if LV_USE_DRAW_ARTVG_STROKE_CACHE
#include "lv_artvg_stroke.h"
#endif

#if LV_USE_DRAW_ARTVG
#if LV_USE_DRAW_ARTVG_VECTOR

#define OPA_MIX(a, b) LV_UDIV255((a) * (b))

static uint32_t lv_color32_to_argb(lv_color32_t c, lv_opa_t opa);
static artvg_alpha_blend_t lv_blend_to_artvg(lv_vector_blend_t blend);
static artvg_pixel_op_t lv_blend_pixel_op_to_artvg(lv_vector_blend_t blend);
static artvg_gradient_spread_t lv_spread_to_artvg(lv_vector_gradient_spread_t s);
static void build_ctrl(artvg_ctrl_t *ctrl, lv_opa_t opa, lv_vector_blend_t blend);
static void build_draw_matrix(lv_matrix_t *m, const lv_area_t *draw_area,
                              const lv_matrix_t *ctx_matrix);
static void build_fill_matrix(lv_matrix_t *result, const lv_matrix_t *draw_m,
                              const lv_matrix_t *fill_m);
static void lv_path_to_artvg(artvg_t *vg, lv_artvg_path_t *lpath,
                             const lv_vector_path_t *path);
static bool tighten_draw_area_by_path(lv_area_t *tight,
                                       const lv_vector_path_t *path,
                                       const lv_matrix_t *ctx_matrix,
                                       const lv_area_t *draw_area);
static void task_draw_cb(void *user_data, const lv_vector_path_t *path,
                         const lv_vector_path_ctx_t *ctx);

static void draw_fill(lv_draw_artvg_unit_t *u, const lv_vector_path_t *path,
                      const lv_vector_path_ctx_t *ctx,
                      const lv_area_t *draw_area, struct mpp_buf *target,
                      artvg_t *vg, lv_artvg_path_t *lpath,
                      const lv_matrix_t *draw_m);
static void draw_solid_fill(artvg_t *vg, struct mpp_buf *target,
                            lv_artvg_path_t *lpath,
                            const lv_vector_path_ctx_t *ctx,
                            const artvg_matrix_t *artvg_m, lv_opa_t opa);
static void draw_linear_grad_fill(artvg_t *vg, struct mpp_buf *target,
                                  lv_artvg_path_t *lpath,
                                  const lv_vector_path_ctx_t *ctx,
                                  const artvg_matrix_t *artvg_m,
                                  const lv_matrix_t *draw_m, lv_opa_t opa);
static void draw_pattern_fill(lv_draw_artvg_unit_t *u, struct mpp_buf *target,
                              lv_artvg_path_t *lpath,
                              const lv_vector_path_t *path,
                              const lv_vector_path_ctx_t *ctx,
                              const lv_matrix_t *draw_m,
                              const lv_area_t *draw_area,
                              lv_opa_t opa);

/**********************
 *   GLOBAL FUNCTIONS
 **********************/

void lv_draw_artvg_vector(lv_draw_task_t *t, const lv_draw_vector_dsc_t *dsc)
{
    if(dsc->task_list == NULL)
        return;

    lv_layer_t *layer = dsc->base.layer;
    if(layer->draw_buf == NULL)
        return;

    lv_draw_artvg_unit_t *u = (lv_draw_artvg_unit_t *)t->draw_unit;

    lv_vector_for_each_destroy_tasks(dsc->task_list, task_draw_cb, u);
    ((lv_draw_vector_dsc_t *)dsc)->task_list = NULL;
}

/**********************
 *   STATIC FUNCTIONS
 **********************/
static bool tighten_draw_area_by_path(lv_area_t *tighten_area,
                                       const lv_vector_path_t *path,
                                       const lv_matrix_t *ctx_matrix,
                                       const lv_area_t *draw_area)
{
    uint32_t n = lv_array_size(&path->points);
    if(n == 0) {
        *tighten_area = *draw_area;
        return true;
    }

    const lv_fpoint_t *pt = lv_array_front(&path->points);

    float min_x = FLT_MAX, min_y = FLT_MAX;
    float max_x = -FLT_MAX, max_y = -FLT_MAX;

    for(uint32_t i = 0; i < n; i++) {
        lv_fpoint_t p = pt[i];
        lv_matrix_transform_point(ctx_matrix, &p);
        if(p.x < min_x) min_x = p.x;
        if(p.y < min_y) min_y = p.y;
        if(p.x > max_x) max_x = p.x;
        if(p.y > max_y) max_y = p.y;
    }

    lv_area_t screen_bbox;
    screen_bbox.x1 = (int32_t)floorf(min_x);
    screen_bbox.y1 = (int32_t)floorf(min_y);
    screen_bbox.x2 = (int32_t)ceilf(max_x);
    screen_bbox.y2 = (int32_t)ceilf(max_y);

    if(_lv_area_intersect(tighten_area, &screen_bbox, draw_area)) {
        return true;
    }

    return false;
}

static void stroke_dsc_to_fill_dsc(lv_vector_fill_dsc_t *fill,
                                    const lv_vector_stroke_dsc_t *stroke)
{
    lv_memzero(fill, sizeof(*fill));
    fill->style = stroke->style;
    fill->color = stroke->color;
    fill->opa = stroke->opa;
    fill->fill_rule = LV_VECTOR_FILL_NONZERO;
    fill->gradient = stroke->gradient;
    fill->matrix = stroke->matrix;
}

static void task_draw_cb(void *user_data, const lv_vector_path_t *path,
                         const lv_vector_path_ctx_t *ctx)
{
    lv_draw_artvg_unit_t *u = user_data;
    artvg_t *vg = u->vg;
    if(!vg) {
        LV_LOG_ERROR("artvg device is NULL");
        return;
    }

    lv_draw_task_t *t = u->task_act;
    lv_layer_t *layer = t->target_layer;
    lv_draw_buf_t *draw_buf = layer->draw_buf;

    if(!path) {
        lv_area_t draw_area;
        if(!_lv_area_intersect(&draw_area, &ctx->scissor_area, &t->clip_area))
            return;

        struct mpp_buf target;
        if(lv_artvg_mpp_buf_init_layer(&target, draw_buf, &draw_area, &layer->buf_area) != 0) {
            LV_LOG_WARN("artvg task rejected: buffer is not DMA-BUF");
            return;
        }

        uint32_t clear_color = lv_color32_to_argb(ctx->fill_dsc.color,
                                                   LV_OPA_MIX2(ctx->fill_dsc.opa, t->opa));
        artvg_clear(vg, &target, clear_color);
        artvg_flush(vg);
#if LV_USE_DRAW_ARTVG_SYNC
        artvg_wait_finish(vg);
#endif

        lv_artvg_mpp_buf_deinit(&target);
        return;
    }

    if(ctx->fill_dsc.opa == LV_OPA_TRANSP && ctx->stroke_dsc.opa == LV_OPA_TRANSP)
        return;

    lv_area_t draw_area;
    if(!_lv_area_intersect(&draw_area, &ctx->scissor_area, &t->clip_area))
        return;

    lv_area_t tighten_area;
    if(!tighten_draw_area_by_path(&tighten_area, path, &ctx->matrix, &draw_area))
        return;
    draw_area = tighten_area;

    /* ---- Pass 1: Fill ---- */
    if(ctx->fill_dsc.opa > LV_OPA_TRANSP) {
        struct mpp_buf target;
        if(lv_artvg_mpp_buf_init_layer(&target, draw_buf, &draw_area, &layer->buf_area) != 0) {
            LV_LOG_WARN("artvg task rejected: buffer is not DMA-BUF");
            return;
        }

        lv_artvg_path_t *lpath = lv_artvg_path_create(vg);
        if(!lpath) {
            LV_LOG_ERROR("Failed to create artvg path for fill");
            lv_artvg_mpp_buf_deinit(&target);
            return;
        }

        lv_path_to_artvg(vg, lpath, path);

        lv_matrix_t draw_m;
        build_draw_matrix(&draw_m, &draw_area, &ctx->matrix);

        draw_fill(u, path, ctx, &draw_area, &target, vg, lpath, &draw_m);

        lv_artvg_mpp_buf_deinit(&target);
    }

    /* ---- Pass 2: Stroke ---- */
    if(ctx->stroke_dsc.opa > LV_OPA_TRANSP) {
        struct mpp_buf target;
        lv_matrix_t draw_m;
        artvg_matrix_t artvg_m;
        artvg_ctrl_t ctrl;
        lv_vector_path_ctx_t stroke_ctx;
        artvg_vector_ctl_t vctl;
        lv_area_t stroke_area;
        lv_artvg_path_t *stroke_lpath = NULL;
#if LV_USE_DRAW_ARTVG_STROKE_CACHE
        lv_cache_entry_t *entry = NULL;
#endif

        /* 1a. Compute stroke_area from expanded-path bounds */
        float smin_x, smin_y, smax_x, smax_y;

#if LV_USE_DRAW_ARTVG_STROKE_CACHE
        entry = lv_artvg_stroke_get(u, path, &ctx->stroke_dsc);
        if(!entry) return;
        stroke_lpath = lv_artvg_stroke_get_path(entry);
        lv_artvg_stroke_get_bounds(entry, &smin_x, &smin_y, &smax_x, &smax_y);
#else
        lv_vector_path_t expanded;
        lv_memzero(&expanded, sizeof(expanded));
        lv_array_init(&expanded.ops, 8, sizeof(lv_vector_path_op_t));
        lv_array_init(&expanded.points, 8, sizeof(lv_fpoint_t));
        if(!lv_artvg_stroke_expand(path, &ctx->stroke_dsc, &expanded)
           || lv_array_size(&expanded.ops) == 0) {
            lv_array_deinit(&expanded.ops);
            lv_array_deinit(&expanded.points);
            return;
        }
        stroke_lpath = lv_artvg_path_create(vg);
        if(!stroke_lpath) {
            lv_array_deinit(&expanded.ops);
            lv_array_deinit(&expanded.points);
            return;
        }
        lv_path_to_artvg(vg, stroke_lpath, &expanded);

        /* Compute bounds from expanded path points */
        const lv_fpoint_t *pt = lv_array_front(&expanded.points);
        uint32_t n = lv_array_size(&expanded.points);
        smin_x = smin_y = FLT_MAX;
        smax_x = smax_y = -FLT_MAX;
        for(uint32_t i = 0; i < n; i++) {
            if(pt[i].x < smin_x) smin_x = pt[i].x;
            if(pt[i].y < smin_y) smin_y = pt[i].y;
            if(pt[i].x > smax_x) smax_x = pt[i].x;
            if(pt[i].y > smax_y) smax_y = pt[i].y;
        }
        lv_array_deinit(&expanded.ops);
        lv_array_deinit(&expanded.points);
#endif

        /* 1b. Transform bounds by ctx->matrix */
        float corners[4][2] = {
            {smin_x, smin_y},
            {smin_x, smax_y},
            {smax_x, smin_y},
            {smax_x, smax_y}
        };
        float osx = FLT_MAX, osy = FLT_MAX, olx = -FLT_MAX, oly = -FLT_MAX;
        for(int ci = 0; ci < 4; ci++) {
            lv_fpoint_t p = {corners[ci][0], corners[ci][1]};
            lv_matrix_transform_point(&ctx->matrix, &p);
            if(p.x < osx) osx = p.x;
            if(p.y < osy) osy = p.y;
            if(p.x > olx) olx = p.x;
            if(p.y > oly) oly = p.y;
        }
        stroke_area.x1 = (int32_t)floorf(osx);
        stroke_area.y1 = (int32_t)floorf(osy);
        stroke_area.x2 = (int32_t)ceilf(olx);
        stroke_area.y2 = (int32_t)ceilf(oly);

        if(!_lv_area_intersect(&stroke_area, &stroke_area, &layer->buf_area))
            goto stroke_done;
        if(!_lv_area_intersect(&stroke_area, &stroke_area, &t->clip_area))
            goto stroke_done;

        /* 2. Build target + matrices + ctrl */
        if(lv_artvg_mpp_buf_init_layer(&target, draw_buf, &stroke_area, &layer->buf_area) != 0) {
            LV_LOG_WARN("artvg task rejected: buffer is not DMA-BUF");
            return;
        }

        build_draw_matrix(&draw_m, &stroke_area, &ctx->matrix);
        lv_memcpy(&artvg_m, &draw_m, sizeof(artvg_matrix_t));

        build_ctrl(&ctrl, LV_OPA_MIX2(u->task_act->opa, ctx->stroke_dsc.opa),
                   ctx->blend_mode);

        stroke_ctx = *ctx;
        stroke_dsc_to_fill_dsc(&stroke_ctx.fill_dsc, &ctx->stroke_dsc);

        vctl = lv_artvg_vctl_init(
            stroke_ctx.fill_dsc.fill_rule == LV_VECTOR_FILL_EVENODD
            ? ARTVG_FILL_EVEN_ODD : ARTVG_FILL_NON_ZERO
        );

        /* 3. Draw */
        if(stroke_ctx.fill_dsc.style == LV_VECTOR_DRAW_STYLE_GRADIENT
           && stroke_ctx.fill_dsc.gradient.style == LV_VECTOR_GRADIENT_STYLE_LINEAR) {
            const lv_vector_gradient_t *gradient = &stroke_ctx.fill_dsc.gradient;
            uint8_t grad_opa = LV_OPA_MIX2(stroke_ctx.fill_dsc.opa,
                                           gradient->stops[0].opa);
            ctrl.src_global_alpha = LV_OPA_MIX2(u->task_act->opa, grad_opa);

            artvg_gradient_t grad = {0};
            grad.count = gradient->stops_count;
            for(uint32_t i = 0; i < grad.count; i++) {
                lv_color32_t c32 = lv_color_to_32(gradient->stops[i].color,
                                                   gradient->stops[i].opa);
                grad.colors[i] = lv_color32_to_argb(c32, LV_OPA_COVER);
                grad.stops[i] = gradient->stops[i].frac;
            }
            grad.spread = lv_spread_to_artvg(gradient->spread);
            grad.precision = ARTVG_GRADIENT_PRECISION_256;

            lv_matrix_t fill_m;
            build_fill_matrix(&fill_m, &draw_m, &stroke_ctx.fill_dsc.matrix);

            lv_fpoint_t gp1 = { gradient->x1, gradient->y1 };
            lv_fpoint_t gp2 = { gradient->x2, gradient->y2 };
            lv_matrix_transform_point(&fill_m, &gp1);
            lv_matrix_transform_point(&fill_m, &gp2);

            grad.start.x = (int32_t)roundf(gp1.x);
            grad.start.y = (int32_t)roundf(gp1.y);
            grad.end.x   = (int32_t)roundf(gp2.x);
            grad.end.y   = (int32_t)roundf(gp2.y);

            artvg_error_t err = artvg_draw_path(vg, &target, stroke_lpath->path,
                                                 &artvg_m, &ctrl, &grad, &vctl);
            if(err != ARTVG_SUCCESS)
                LV_LOG_ERROR("artvg_draw_path stroke gradient failed: %d", err);
        } else {
            artvg_gradient_t grad = {0};
            grad.count = 1;
            grad.colors[0] = lv_color32_to_argb(stroke_ctx.fill_dsc.color,
                                                  LV_OPA_COVER);
            grad.stops[0] = 0;
            grad.precision = ARTVG_GRADIENT_PRECISION_NONE;

            artvg_error_t err = artvg_draw_path(vg, &target, stroke_lpath->path,
                                                 &artvg_m, &ctrl, &grad, &vctl);
            if(err != ARTVG_SUCCESS)
                LV_LOG_ERROR("artvg_draw_path stroke failed: %d", err);
        }

        artvg_flush(vg);

        /* 4. Cleanup */
        lv_artvg_mpp_buf_deinit(&target);

    stroke_done:
#if LV_USE_DRAW_ARTVG_STROKE_CACHE
    if(entry)
        lv_artvg_stroke_drop(u, entry);
#elif !LV_USE_DRAW_ARTVG_SYNC
    if(stroke_lpath) {
        uint32_t batch_id;
        artvg_get_flush_batch(vg, &batch_id);
        lv_artvg_cache_add(u->resource_cache, stroke_lpath, batch_id,
                           lv_artvg_cache_path_destory_cb, NULL);
    }
#else
    if(stroke_lpath) {
        artvg_wait_finish(vg);
        lv_artvg_path_destroy(stroke_lpath);
    }
#endif
    }
}

static void draw_fill(lv_draw_artvg_unit_t *u, const lv_vector_path_t *path,
                      const lv_vector_path_ctx_t *ctx,
                      const lv_area_t *draw_area, struct mpp_buf *target,
                      artvg_t *vg, lv_artvg_path_t *lpath,
                      const lv_matrix_t *draw_m)
{
    artvg_matrix_t artvg_m;
    lv_memcpy(&artvg_m, draw_m, sizeof(artvg_matrix_t));

    switch(ctx->fill_dsc.style) {
    case LV_VECTOR_DRAW_STYLE_SOLID:
        draw_solid_fill(vg, target, lpath, ctx, &artvg_m, u->task_act->opa);
        break;
    case LV_VECTOR_DRAW_STYLE_GRADIENT:
        if(ctx->fill_dsc.gradient.style == LV_VECTOR_GRADIENT_STYLE_LINEAR)
            draw_linear_grad_fill(vg, target, lpath, ctx, &artvg_m, draw_m, u->task_act->opa);
        break;
    case LV_VECTOR_DRAW_STYLE_PATTERN:
        draw_pattern_fill(u, target, lpath, path, ctx, draw_m,
                          draw_area, u->task_act->opa);
        break;
    default:
        LV_LOG_WARN("unsupported fill style: %d", ctx->fill_dsc.style);
        break;
    }
}

static void draw_solid_fill(artvg_t *vg, struct mpp_buf *target,
                            lv_artvg_path_t *lpath,
                            const lv_vector_path_ctx_t *ctx,
                            const artvg_matrix_t *artvg_m, lv_opa_t opa)
{
    artvg_ctrl_t ctrl;
    build_ctrl(&ctrl, LV_OPA_MIX2(opa, ctx->fill_dsc.opa), ctx->blend_mode);

    artvg_gradient_t grad = {0};
    grad.count = 1;
    grad.colors[0] = lv_color32_to_argb(ctx->fill_dsc.color, LV_OPA_COVER);
    grad.stops[0] = 0;
    grad.precision = ARTVG_GRADIENT_PRECISION_NONE;

    artvg_vector_ctl_t vctl = lv_artvg_vctl_init(
        ctx->fill_dsc.fill_rule == LV_VECTOR_FILL_EVENODD
        ? ARTVG_FILL_EVEN_ODD : ARTVG_FILL_NON_ZERO
    );

    artvg_error_t err = artvg_draw_path(vg, target, lpath->path,
                                         (artvg_matrix_t *)artvg_m,
                                         &ctrl, &grad, &vctl);
    if(err != ARTVG_SUCCESS)
        LV_LOG_ERROR("artvg_draw_path failed: %d", err);

    artvg_flush(vg);
#if !LV_USE_DRAW_ARTVG_SYNC
    uint32_t batch_id;
    artvg_get_flush_batch(vg, &batch_id);
    lv_artvg_cache_add(s_artvg_unit->resource_cache, lpath, batch_id,
                       lv_artvg_cache_path_destory_cb, NULL);
#else
    artvg_wait_finish(vg);
    lv_artvg_path_destroy(lpath);
#endif
}

static void draw_linear_grad_fill(artvg_t *vg, struct mpp_buf *target,
                                  lv_artvg_path_t *lpath,
                                  const lv_vector_path_ctx_t *ctx,
                                  const artvg_matrix_t *artvg_m,
                                  const lv_matrix_t *draw_m, lv_opa_t opa)
{
    const lv_vector_gradient_t *gradient = &ctx->fill_dsc.gradient;
    uint8_t grad_opa = LV_OPA_MIX2(ctx->fill_dsc.opa, gradient->stops[0].opa);

    artvg_ctrl_t ctrl;
    build_ctrl(&ctrl, LV_OPA_MIX2(opa, grad_opa), ctx->blend_mode);

    artvg_gradient_t grad = {0};

    grad.count = gradient->stops_count;
    for(uint32_t i = 0; i < grad.count; i++) {
        lv_color32_t c32 = lv_color_to_32(gradient->stops[i].color,
                                          gradient->stops[i].opa);
        grad.colors[i] = lv_color32_to_argb(c32, LV_OPA_COVER);
        grad.stops[i] = gradient->stops[i].frac;
    }
    grad.spread = lv_spread_to_artvg(gradient->spread);
    grad.precision = ARTVG_GRADIENT_PRECISION_256;

    lv_matrix_t fill_m;
    build_fill_matrix(&fill_m, draw_m, &ctx->fill_dsc.matrix);

    lv_fpoint_t gp1 = { gradient->x1, gradient->y1 };
    lv_fpoint_t gp2 = { gradient->x2, gradient->y2 };
    lv_matrix_transform_point(&fill_m, &gp1);
    lv_matrix_transform_point(&fill_m, &gp2);

    grad.start.x = (int32_t)roundf(gp1.x);
    grad.start.y = (int32_t)roundf(gp1.y);
    grad.end.x   = (int32_t)roundf(gp2.x);
    grad.end.y   = (int32_t)roundf(gp2.y);

    artvg_vector_ctl_t vctl = lv_artvg_vctl_init(
        ctx->fill_dsc.fill_rule == LV_VECTOR_FILL_EVENODD
        ? ARTVG_FILL_EVEN_ODD : ARTVG_FILL_NON_ZERO
    );

    artvg_error_t err = artvg_draw_path(vg, target, lpath->path,
                                         (artvg_matrix_t *)artvg_m,
                                         &ctrl, &grad, &vctl);
    if(err != ARTVG_SUCCESS)
        LV_LOG_ERROR("artvg_draw_path failed: %d", err);

    artvg_flush(vg);
#if !LV_USE_DRAW_ARTVG_SYNC
    uint32_t batch_id;
    artvg_get_flush_batch(vg, &batch_id);
    lv_artvg_cache_add(s_artvg_unit->resource_cache, lpath, batch_id,
                       lv_artvg_cache_path_destory_cb, NULL);
#else
    artvg_wait_finish(vg);
    lv_artvg_path_destroy(lpath);
#endif
}

static inline void set_mpp_crop(struct mpp_buf *buf, const lv_area_t *area)
{
    buf->crop_en = 1;
    buf->crop.x = area->x1;
    buf->crop.y = area->y1;
    buf->crop.width = lv_area_get_width(area);
    buf->crop.height = lv_area_get_height(area);
}

static bool _matrix_is_blit_rotation(const lv_matrix_t *m, artvg_rotate_t *rot)
{
    const float eps = 0.001f;
    float a = m->m[0][0], b = m->m[0][1];
    float c = m->m[1][0], d = m->m[1][1];
    float tx = m->m[0][2], ty = m->m[1][2];

    if(fabsf(tx - roundf(tx)) > eps || fabsf(ty - roundf(ty)) > eps)
        return false;

    if(fabsf(a - 1.0f) < eps && fabsf(b) < eps && fabsf(c) < eps && fabsf(d - 1.0f) < eps) {
        *rot = ARTVG_ROTATE_0;
        return true;
    }
    if(fabsf(a) < eps && fabsf(b + 1.0f) < eps && fabsf(c - 1.0f) < eps && fabsf(d) < eps) {
        *rot = ARTVG_ROTATE_90;
        return true;
    }
    if(fabsf(a + 1.0f) < eps && fabsf(b) < eps && fabsf(c) < eps && fabsf(d + 1.0f) < eps) {
        *rot = ARTVG_ROTATE_180;
        return true;
    }
    if(fabsf(a) < eps && fabsf(b - 1.0f) < eps && fabsf(c + 1.0f) < eps && fabsf(d) < eps) {
        *rot = ARTVG_ROTATE_270;
        return true;
    }
    return false;
}

static void draw_pattern_fill(lv_draw_artvg_unit_t *u, struct mpp_buf *target,
                              lv_artvg_path_t *lpath,
                              const lv_vector_path_t *path,
                              const lv_vector_path_ctx_t *ctx,
                              const lv_matrix_t *draw_m,
                              const lv_area_t *draw_area,
                              lv_opa_t opa)
{
    artvg_t *vg = u->vg;

    const lv_draw_image_dsc_t *img_dsc = &ctx->fill_dsc.img_dsc;

    lv_image_decoder_dsc_t decoder_dsc;
    lv_result_t decode_res = lv_image_decoder_open(&decoder_dsc, img_dsc->src, NULL);
    if(decode_res != LV_RESULT_OK) {
        LV_LOG_ERROR("Failed to open pattern image (decode_res=%d)", decode_res);
        lv_artvg_path_destroy(lpath);
        return;
    }

    const lv_draw_buf_t *decoded = decoder_dsc.decoded;
    if(!decoded) {
        lv_image_decoder_close(&decoder_dsc);
        LV_LOG_ERROR("Pattern image not decoded (decoded is NULL)");
        lv_artvg_path_destroy(lpath);
        return;
    }

    int32_t img_w = decoded->header.w;
    int32_t img_h = decoded->header.h;

    lv_layer_t *layer = u->task_act->target_layer;

    /* Build fill matrix */
    lv_matrix_t fill_m;

    if(ctx->fill_dsc.fill_units == LV_VECTOR_FILL_UNITS_OBJECT_BOUNDING_BOX) {
        float min_x = FLT_MAX, min_y = FLT_MAX;
        const lv_fpoint_t *pt = lv_array_front(&path->points);
        uint32_t n = lv_array_size(&path->points);
        for(uint32_t i = 0; i < n; i++) {
            if(pt[i].x < min_x) min_x = pt[i].x;
            if(pt[i].y < min_y) min_y = pt[i].y;
        }
        lv_memcpy(&fill_m, draw_m, sizeof(lv_matrix_t));
        lv_matrix_translate(&fill_m, min_x, min_y);
        lv_matrix_multiply(&fill_m, &ctx->fill_dsc.matrix);
    } else {
        build_fill_matrix(&fill_m, draw_m, &ctx->fill_dsc.matrix);
    }

    /* Image control (shared). Note: blit/affine handle ARGB images,
       not A8-only vector draws — src_alpha_mode MIXED is correct here,
       and src_global_alpha includes both img_dsc->opa and task opa. */
    artvg_ctrl_t img_ctrl = {0};
    img_ctrl.alpha_en = 1;
    img_ctrl.alpha_rules = lv_blend_to_artvg(ctx->blend_mode);
    img_ctrl.pixel_op = lv_blend_pixel_op_to_artvg(ctx->blend_mode);
    img_ctrl.src_alpha_mode = ARTVG_ALPHA_MIXED;
    img_ctrl.src_global_alpha = LV_OPA_MIX2(img_dsc->opa, opa);

    /* Source buffer from decoded image */
    struct mpp_buf src = {0};
    if(lv_artvg_mpp_buf_init(&src, decoded) != 0) {
        LV_LOG_WARN("artvg task rejected: buffer is not DMA-BUF");
        lv_image_decoder_close(&decoder_dsc);
        lv_artvg_path_destroy(lpath);
        return;
    }

    src.crop_en = 0;

    lv_matrix_t inv_fill;
    if(!lv_matrix_inverse(&inv_fill, &fill_m)) {
        LV_LOG_ERROR("Pattern fill matrix is not invertible");
        lv_image_decoder_close(&decoder_dsc);
        lv_artvg_path_destroy(lpath);
        return;
    }

    lv_area_t img_bounds = {0, 0, img_w - 1, img_h - 1};
    lv_area_t img_bb = img_bounds;
    lv_area_t rel_bb = lv_matrix_transform_area(&fill_m, &img_bb);
    lv_area_t screen_bb;
    lv_area_copy(&screen_bb, &rel_bb);
    lv_area_move(&screen_bb, draw_area->x1, draw_area->y1);

    lv_area_t clipped = {0};
    lv_area_t src_area = {0};
    lv_area_t dst_area = {0};
    lv_matrix_t affine_lv;
    artvg_rotate_t blit_rot = ARTVG_ROTATE_0;
    bool use_blit = false;
    bool use_affine = false;

    if(_matrix_is_blit_rotation(&fill_m, &blit_rot)
       && _lv_area_intersect(&clipped, &screen_bb, draw_area)) {
        lv_area_t clipped_rel;
        lv_area_copy(&clipped_rel, &clipped);
        lv_area_move(&clipped_rel, -draw_area->x1, -draw_area->y1);

        lv_area_t src_preimage = lv_matrix_transform_area(&inv_fill, &clipped_rel);
        if(_lv_area_intersect(&src_area, &src_preimage, &img_bounds)) {
            int32_t src_w = lv_area_get_width(&src_area);
            int32_t src_h = lv_area_get_height(&src_area);
            int32_t dst_w = lv_area_get_width(&clipped);
            int32_t dst_h = lv_area_get_height(&clipped);
            bool swap = (blit_rot == ARTVG_ROTATE_90 || blit_rot == ARTVG_ROTATE_270);

            if((swap && src_w == dst_h && src_h == dst_w)
               || (!swap && src_w == dst_w && src_h == dst_h)) {
                lv_area_copy(&dst_area, &clipped);
                lv_area_move(&dst_area, -layer->buf_area.x1, -layer->buf_area.y1);
                use_blit = true;
            }
        }
    }

    if(!use_blit) {
        lv_area_t dst_bounds = {0, 0, lv_area_get_width(draw_area) - 1,
                                lv_area_get_height(draw_area) - 1};
        if(_lv_area_intersect(&clipped, &rel_bb, &dst_bounds)) {
            lv_area_t src_preimage = lv_matrix_transform_area(&inv_fill, &clipped);
            if(_lv_area_intersect(&src_area, &src_preimage, &img_bounds)) {
                lv_area_t dst_screen;
                lv_area_copy(&dst_screen, &clipped);
                lv_area_move(&dst_screen, draw_area->x1, draw_area->y1);
                lv_area_copy(&dst_area, &dst_screen);
                lv_area_move(&dst_area, -layer->buf_area.x1, -layer->buf_area.y1);

                lv_matrix_identity(&affine_lv);
                lv_matrix_translate(&affine_lv, -(float)clipped.x1, -(float)clipped.y1);
                lv_matrix_multiply(&affine_lv, &fill_m);
                lv_matrix_translate(&affine_lv, (float)src_area.x1, (float)src_area.y1);

                lv_matrix_t phase_pre, phase_post;
                lv_matrix_identity(&phase_pre);
                lv_matrix_translate(&phase_pre, -0.5f, -0.5f);
                lv_matrix_multiply(&phase_pre, &affine_lv);
                lv_matrix_identity(&phase_post);
                lv_matrix_translate(&phase_post, 0.5f, 0.5f);
                lv_matrix_multiply(&phase_pre, &phase_post);
                lv_memcpy(&affine_lv, &phase_pre, sizeof(affine_lv));
                use_affine = true;
            }
        }
    }

    if(!use_blit && !use_affine) {
        lv_image_decoder_close(&decoder_dsc);
        lv_artvg_path_destroy(lpath);
        lv_artvg_mpp_buf_deinit(&src);
        return;
    }

    int32_t mask_w = lv_area_get_width(&src_area);
    int32_t mask_h = lv_area_get_height(&src_area);

    struct mpp_buf *mask_buf = artvg_allocate(vg, mask_w, mask_h, MPP_FMT_A8);
    if(!mask_buf) {
        LV_LOG_ERROR("Failed to allocate pattern mask buffer (%dx%d A8)", mask_w, mask_h);
        lv_image_decoder_close(&decoder_dsc);
        lv_artvg_path_destroy(lpath);
        lv_artvg_mpp_buf_deinit(&src);
        return;
    }

    artvg_gradient_t mask_grad = {0};
    mask_grad.count = 1;
    mask_grad.colors[0] = 0xFFFFFFFF;
    mask_grad.stops[0] = 0;
    mask_grad.precision = ARTVG_GRADIENT_PRECISION_NONE;

    artvg_vector_ctl_t vctl = lv_artvg_vctl_init(
        ctx->fill_dsc.fill_rule == LV_VECTOR_FILL_EVENODD
        ? ARTVG_FILL_EVEN_ODD : ARTVG_FILL_NON_ZERO
    );

    lv_matrix_t mask_lv;
    lv_matrix_identity(&mask_lv);
    lv_matrix_translate(&mask_lv, -(float)src_area.x1, -(float)src_area.y1);
    lv_matrix_multiply(&mask_lv, &inv_fill);
    lv_matrix_multiply(&mask_lv, draw_m);
    artvg_matrix_t mask_m;
    lv_memcpy(&mask_m, &mask_lv, sizeof(mask_m));

    artvg_error_t err = artvg_draw_path(vg, mask_buf, lpath->path,
                                        &mask_m, NULL, &mask_grad, &vctl);
    if(err != ARTVG_SUCCESS) {
        LV_LOG_ERROR("artvg_draw_path to mask failed: %d", err);
        artvg_free(vg, mask_buf);
        lv_image_decoder_close(&decoder_dsc);
        lv_artvg_path_destroy(lpath);
        lv_artvg_mpp_buf_deinit(&src);
        return;
    }

    mask_buf->crop_en = 1;
    mask_buf->crop.x = 0;
    mask_buf->crop.y = 0;
    mask_buf->crop.width = mask_w;
    mask_buf->crop.height = mask_h;

    set_mpp_crop(&src, &src_area);
    set_mpp_crop(target, &dst_area);

    if(use_blit) {
        artvg_blit_ctl_t blit_ctl = { .rotate = blit_rot, .mirror = ARTVG_MIRROR_NONE };
        err = artvg_blit(vg, &src, target, mask_buf, &img_ctrl, &blit_ctl);
        if(err != ARTVG_SUCCESS)
            LV_LOG_ERROR("artvg_blit for pattern failed: %d", err);
    }
    else {
        artvg_transform_edge_t edge = {
            .fill_en = 1,
            .pad_mode = ARTVG_PAD_MODE_FIXED_COLOR,
            .fill_color = 0x00000000,
        };
        err = artvg_affine(vg, &src, target, mask_buf,
                           (artvg_matrix_t *)&affine_lv, &img_ctrl, &edge);
        if(err != ARTVG_SUCCESS)
            LV_LOG_ERROR("artvg_affine for pattern failed: %d", err);
    }

    artvg_flush(vg);

#if !LV_USE_DRAW_ARTVG_SYNC
    uint32_t batch_id;
    artvg_get_flush_batch(vg, &batch_id);

    lv_image_decoder_dsc_t *decoder_dsc_ptr =
        (lv_image_decoder_dsc_t *)lv_malloc(sizeof(lv_image_decoder_dsc_t));
    lv_memcpy(decoder_dsc_ptr, &decoder_dsc, sizeof(lv_image_decoder_dsc_t));

    lv_artvg_cache_add(u->resource_cache, mask_buf, batch_id,
                       lv_artvg_mask_image_destory_cb, vg);
    lv_artvg_cache_add(u->resource_cache, decoder_dsc_ptr, batch_id,
                       lv_artvg_cache_image_decoder_close_cb, NULL);
    lv_artvg_cache_add(u->resource_cache, lpath, batch_id,
                       lv_artvg_cache_path_destory_cb, NULL);
#else
    artvg_wait_finish(vg);
    artvg_free(vg, mask_buf);
    lv_image_decoder_close(&decoder_dsc);
    lv_artvg_path_destroy(lpath);
#endif
    lv_artvg_mpp_buf_deinit(&src);
}

static void lv_path_to_artvg(artvg_t *vg, lv_artvg_path_t *lpath,
                             const lv_vector_path_t *path)
{
    const lv_vector_path_op_t *ops = lv_array_front(&path->ops);
    const lv_fpoint_t *point = lv_array_front(&path->points);
    const uint32_t op_size = lv_array_size(&path->ops);
    uint32_t pidx = 0;

    float first_x = 0;
    float first_y = 0;
    bool has_first = false;
    bool closed = true;

    for(uint32_t i = 0; i < op_size; i++) {
        switch(ops[i]) {
        case LV_VECTOR_PATH_OP_MOVE_TO:
            /* SW auto-closes open subpaths; mimic it for HW */
            if(has_first && !closed)
                lv_artvg_path_line_to(lpath, first_x, first_y);
            first_x = point[pidx].x;
            first_y = point[pidx].y;
            has_first = true;
            closed = false;
            lv_artvg_path_move_to(lpath, point[pidx].x, point[pidx].y);
            pidx += 1;
            break;
        case LV_VECTOR_PATH_OP_LINE_TO:
            lv_artvg_path_line_to(lpath, point[pidx].x, point[pidx].y);
            pidx += 1;
            break;
        case LV_VECTOR_PATH_OP_QUAD_TO:
            lv_artvg_path_quad_to(lpath,
                                  point[pidx].x, point[pidx].y,
                                  point[pidx + 1].x, point[pidx + 1].y);
            pidx += 2;
            break;
        case LV_VECTOR_PATH_OP_CUBIC_TO:
            lv_artvg_path_cubic_to(lpath,
                                   point[pidx].x, point[pidx].y,
                                   point[pidx + 1].x, point[pidx + 1].y,
                                   point[pidx + 2].x, point[pidx + 2].y);
            pidx += 3;
            break;
        case LV_VECTOR_PATH_OP_CLOSE:
            if(has_first)
                lv_artvg_path_line_to(lpath, first_x, first_y);
            closed = true;
            break;
        default:
            LV_LOG_WARN("unknown path op: %d", ops[i]);
            break;
        }
    }

    if(has_first && !closed)
        lv_artvg_path_line_to(lpath, first_x, first_y);

    lv_artvg_path_finish(lpath);
}

static void build_ctrl(artvg_ctrl_t *ctrl, lv_opa_t opa, lv_vector_blend_t blend)
{
    /* Vector draw: HW generates A8 mask only. Color alpha is ignored.
       All opacity controlled by src_global_alpha. */
    lv_memzero(ctrl, sizeof(artvg_ctrl_t));

    ctrl->alpha_en = 1;
    ctrl->alpha_rules = lv_blend_to_artvg(blend);
    ctrl->pixel_op = lv_blend_pixel_op_to_artvg(blend);
    ctrl->src_alpha_mode = ARTVG_ALPHA_MIXED;
    ctrl->src_global_alpha = opa;
}

static void build_draw_matrix(lv_matrix_t *m, const lv_area_t *draw_area,
                              const lv_matrix_t *ctx_matrix)
{
    lv_matrix_identity(m);
    lv_matrix_translate(m, -(float)draw_area->x1, -(float)draw_area->y1);
    lv_matrix_multiply(m, ctx_matrix);
}

static void build_fill_matrix(lv_matrix_t *result, const lv_matrix_t *draw_m,
                              const lv_matrix_t *fill_m)
{
    lv_memcpy(result, draw_m, sizeof(lv_matrix_t));
    lv_matrix_multiply(result, fill_m);
}

static uint32_t lv_color32_to_argb(lv_color32_t c, lv_opa_t opa)
{
    uint8_t a = LV_OPA_MIX2(c.alpha, opa);
    return ((uint32_t)a << 24) | ((uint32_t)c.red << 16) |
           ((uint32_t)c.green << 8) | (uint32_t)c.blue;
}

static artvg_gradient_spread_t lv_spread_to_artvg(lv_vector_gradient_spread_t s)
{
    switch(s) {
    case LV_VECTOR_GRADIENT_SPREAD_PAD:
        return ARTVG_GRADIENT_SPREAD_PAD;
    case LV_VECTOR_GRADIENT_SPREAD_REPEAT:
        return ARTVG_GRADIENT_SPREAD_REPEAT;
    case LV_VECTOR_GRADIENT_SPREAD_REFLECT:
        return ARTVG_GRADIENT_SPREAD_REFLECT;
    default:
        return ARTVG_GRADIENT_SPREAD_PAD;
    }
}

static artvg_alpha_blend_t lv_blend_to_artvg(lv_vector_blend_t blend)
{
    switch(blend) {
    case LV_VECTOR_BLEND_SRC_OVER:   return ARTVG_BLEND_SRC_OVER;
    case LV_VECTOR_BLEND_SCREEN:     return ARTVG_BLEND_ADD;
    case LV_VECTOR_BLEND_NONE:       return ARTVG_BLEND_SRC;
    case LV_VECTOR_BLEND_ADDITIVE:   return ARTVG_BLEND_ADD;
    case LV_VECTOR_BLEND_SRC_IN:     return ARTVG_BLEND_SRC_IN;
    case LV_VECTOR_BLEND_DST_OVER:   return ARTVG_BLEND_DST_OVER;
    case LV_VECTOR_BLEND_DST_IN:     return ARTVG_BLEND_DST_IN;
    default:                         return ARTVG_BLEND_SRC_OVER;
    }
}

static artvg_pixel_op_t lv_blend_pixel_op_to_artvg(lv_vector_blend_t blend)
{
    switch(blend) {
    case LV_VECTOR_BLEND_MULTIPLY:   return ARTVG_PIXEL_OP_MULTIPLY;
    case LV_VECTOR_BLEND_SUBTRACTIVE: return ARTVG_PIXEL_OP_SUBTRACT;
    default:                         return ARTVG_PIXEL_OP_NONE;
    }
}

#endif /* LV_USE_DRAW_ARTVG_VECTOR */
#endif /* LV_USE_DRAW_ARTVG */
