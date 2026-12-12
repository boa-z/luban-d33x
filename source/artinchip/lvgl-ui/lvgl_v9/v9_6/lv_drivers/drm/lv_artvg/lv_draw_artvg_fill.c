/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  ZeQuan Liang <zequan.liang@artinchip.com>
 */

#include "lv_draw_artvg.h"
#include "lv_artvg_cache.h"
#include "math.h"

#if LV_USE_DRAW_ARTVG
#if LV_USE_DRAW_ARTVG_FILL

void lv_draw_artvg_fill(lv_draw_task_t * t, const lv_draw_fill_dsc_t * dsc, const lv_area_t * coords)
{
    lv_area_t draw_area;
    if(!_lv_area_intersect(&draw_area, coords, &t->clip_area)) return;

    lv_draw_artvg_unit_t *unit = (lv_draw_artvg_unit_t *)t->draw_unit;
    artvg_t *vg = unit->vg;
    if(!vg) {
        LV_LOG_WARN("artvg device is NULL");
        return;
    }

    if(dsc->grad.dir == LV_GRAD_DIR_RADIAL || dsc->grad.dir == LV_GRAD_DIR_CONICAL) {
        LV_LOG_WARN("artvg doesn't support radial/conical gradient");
        return;
    }

    lv_layer_t * layer = t->target_layer;
    lv_draw_buf_t * draw_buf = layer->draw_buf;

    struct mpp_buf target;
    if(lv_artvg_mpp_buf_init_layer(&target, draw_buf, &draw_area, &layer->buf_area) != 0) {
        LV_LOG_WARN("artvg task rejected: buffer is not DMA-BUF");
        return;
    }

    artvg_ctrl_t ctrl = {0};
    uint8_t stops_opa = LV_OPA_COVER;
    uint8_t dsc_opa = dsc->opa;

    if (dsc->grad.dir != LV_GRAD_DIR_NONE) {
        stops_opa = dsc->grad.stops[0].opa;
    }

    ctrl.src_alpha_mode = ARTVG_ALPHA_MIXED;
    ctrl.src_global_alpha = LV_OPA_MIX2(dsc_opa, stops_opa);

    /* Vector draw: HW generates A8 mask only. Color alpha is ignored. All opacity controlled by src_global_alpha. */
    if(dsc_opa < LV_OPA_COVER || stops_opa < LV_OPA_COVER || dsc->radius > 0) {
        ctrl.alpha_en = 1;
        ctrl.alpha_rules = ARTVG_BLEND_SRC_OVER;
    } else {
        ctrl.alpha_en = 0;
    }

    int32_t coords_offset_x = coords->x1 - draw_area.x1;
    int32_t coords_offset_y = coords->y1 - draw_area.y1;

    artvg_gradient_t gradient = {0};
    lv_artvg_gradient_init(&gradient, &dsc->grad, dsc->color,
                           coords_offset_x, coords_offset_y,
                           lv_area_get_width(coords), lv_area_get_height(coords),
                           LV_OPA_COVER);

    if(dsc->radius > 0) {
        lv_artvg_path_t * path = lv_artvg_path_create(vg);
        if(!path) {
            LV_LOG_WARN("Failed to create artvg path");
            lv_artvg_mpp_buf_deinit(&target);
            return;
        }

        lv_artvg_path_append_rect(path, coords->x1, coords->y1,
                                  lv_area_get_width(coords), lv_area_get_height(coords),
                                  dsc->radius);
        lv_artvg_path_finish(path);

        artvg_vector_ctl_t vctl = lv_artvg_vctl_init(ARTVG_FILL_NON_ZERO);

        artvg_matrix_t matrix;
        lv_artvg_matrix_init_translate(&matrix, -draw_area.x1, -draw_area.y1);

        artvg_error_t err = artvg_draw_path(vg, &target, path->path,
                                            &matrix, &ctrl,
                                            &gradient, &vctl);
        if(err != ARTVG_SUCCESS) {
            LV_LOG_WARN("artvg_draw_path failed: %d", err);
            lv_artvg_path_destroy(path);
            lv_artvg_mpp_buf_deinit(&target);
            return;
        }

        lv_artvg_path_flush_and_cache(vg, unit->resource_cache, path);
    } else {
        artvg_error_t err = artvg_fill_gradient(vg, &target, &ctrl, &gradient);
        if(err != ARTVG_SUCCESS) {
            lv_artvg_mpp_buf_deinit(&target);
            return;
        }
        artvg_flush(vg);
#if LV_USE_DRAW_ARTVG_SYNC
        artvg_wait_finish(vg);
#endif
    }

    lv_artvg_mpp_buf_deinit(&target);
}

void lv_draw_artvg_fake(lv_draw_task_t * t, const lv_area_t * coords, int32_t radius,
                        uint32_t argb)
{
    lv_area_t draw_area;
    if(!_lv_area_intersect(&draw_area, coords, &t->clip_area)) return;

    lv_draw_artvg_unit_t *unit = (lv_draw_artvg_unit_t *)t->draw_unit;
    artvg_t *vg = unit->vg;

    lv_layer_t * layer = t->target_layer;
    lv_draw_buf_t * draw_buf = layer->draw_buf;

    struct mpp_buf target;
    if(lv_artvg_mpp_buf_init_layer(&target, draw_buf, &draw_area, &layer->buf_area) != 0)
        return;

    artvg_ctrl_t ctrl = {0};

    ctrl.src_alpha_mode = ARTVG_ALPHA_MIXED;
    ctrl.src_global_alpha = (argb >> 24) & 0xff;
    ctrl.alpha_en = 1;
    ctrl.alpha_rules = ARTVG_BLEND_SRC;

    lv_draw_fill_dsc_t dsc;
    lv_draw_fill_dsc_init(&dsc);
    dsc.color.blue = argb & 0xff;
    dsc.color.green = (argb >> 8) & 0xff;
    dsc.color.red = (argb >> 16) & 0xff;
    dsc.opa = LV_OPA_COVER;

    artvg_gradient_t gradient = {0};
    lv_artvg_gradient_init(&gradient, &dsc.grad, dsc.color,
                           coords->x1 - draw_area.x1, coords->y1 - draw_area.y1,
                           lv_area_get_width(coords), lv_area_get_height(coords),
                           LV_OPA_COVER);

    if(radius > 0) {
        lv_artvg_path_t * path = lv_artvg_path_create(vg);
        if(!path) {
            lv_artvg_mpp_buf_deinit(&target);
            return;
        }

        lv_artvg_path_append_rect(path, coords->x1, coords->y1,
                                  lv_area_get_width(coords), lv_area_get_height(coords),
                                  (float)radius);
        lv_artvg_path_finish(path);

        artvg_vector_ctl_t vctl = lv_artvg_vctl_init(ARTVG_FILL_NON_ZERO);

        artvg_matrix_t matrix;
        lv_artvg_matrix_init_translate(&matrix, -draw_area.x1, -draw_area.y1);

        artvg_error_t derr = artvg_draw_path(vg, &target, path->path, &matrix, &ctrl, &gradient, &vctl);
        if(derr != ARTVG_SUCCESS) {
            lv_artvg_path_destroy(path);
            lv_artvg_mpp_buf_deinit(&target);
            return;
        }

        lv_artvg_path_flush_and_cache(vg, unit->resource_cache, path);
    } else if(artvg_fill_gradient(vg, &target, &ctrl, &gradient) == ARTVG_SUCCESS) {
        artvg_flush(vg);
#if LV_USE_DRAW_ARTVG_SYNC
        artvg_wait_finish(vg);
#endif
    }

    lv_artvg_mpp_buf_deinit(&target);
}

#endif /* LV_USE_DRAW_ARTVG_FILL */
#endif /* LV_USE_DRAW_ARTVG */
