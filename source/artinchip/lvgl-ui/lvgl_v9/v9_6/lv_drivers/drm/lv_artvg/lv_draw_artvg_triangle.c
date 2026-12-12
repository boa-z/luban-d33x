/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  ZeQuan Liang <zequan.liang@artinchip.com>
 */

#include "lv_draw_artvg.h"

#if LV_USE_DRAW_ARTVG
#if LV_USE_DRAW_ARTVG_TRIANGLE

void lv_draw_artvg_triangle(lv_draw_task_t *t, const lv_draw_triangle_dsc_t *dsc)
{
    if(dsc->grad.dir == LV_GRAD_DIR_RADIAL || dsc->grad.dir == LV_GRAD_DIR_CONICAL) {
        LV_LOG_WARN("artvg triangle doesn't support radial/conical gradient");
        return;
    }

    lv_draw_artvg_unit_t *artvg_unit = (lv_draw_artvg_unit_t *)t->draw_unit;
    artvg_t *vg = artvg_unit->vg;
    if(!vg) {
        LV_LOG_ERROR("artvg device is NULL");
        return;
    }

    lv_area_t coords;
    coords.x1 = (int32_t)LV_MIN3(dsc->p[0].x, dsc->p[1].x, dsc->p[2].x);
    coords.y1 = (int32_t)LV_MIN3(dsc->p[0].y, dsc->p[1].y, dsc->p[2].y);
    coords.x2 = (int32_t)LV_MAX3(dsc->p[0].x, dsc->p[1].x, dsc->p[2].x);
    coords.y2 = (int32_t)LV_MAX3(dsc->p[0].y, dsc->p[1].y, dsc->p[2].y);

    lv_area_t draw_area;
    if(!_lv_area_intersect(&draw_area, &coords, &t->clip_area))
        return;

    lv_artvg_path_t *lpath = lv_artvg_path_create(vg);
    if(!lpath) {
        LV_LOG_ERROR("Failed to create artvg path");
        return;
    }

    lv_artvg_path_move_to(lpath, (float)dsc->p[0].x, (float)dsc->p[0].y);
    lv_artvg_path_line_to(lpath, (float)dsc->p[1].x, (float)dsc->p[1].y);
    lv_artvg_path_line_to(lpath, (float)dsc->p[2].x, (float)dsc->p[2].y);
    lv_artvg_path_line_to(lpath, (float)dsc->p[0].x, (float)dsc->p[0].y);
    lv_artvg_path_finish(lpath);

    lv_layer_t *layer = t->target_layer;
    lv_draw_buf_t *draw_buf = layer->draw_buf;

    struct mpp_buf target;
    if(lv_artvg_mpp_buf_init_layer(&target, draw_buf, &draw_area, &layer->buf_area) != 0) {
        LV_LOG_WARN("artvg task rejected: buffer is not DMA-BUF");
        lv_artvg_path_destroy(lpath);
        return;
    }

    artvg_ctrl_t ctrl = {0};
    uint8_t stops_opa = LV_OPA_COVER;
    uint8_t dsc_opa = dsc->opa;

    if (dsc->grad.dir != LV_GRAD_DIR_NONE) {
        stops_opa = dsc->grad.stops[0].opa;
    }

    /* Vector draw: HW generates A8 mask only. Color alpha is ignored. All opacity controlled by src_global_alpha. */
    ctrl.alpha_en = 1;
    ctrl.alpha_rules = ARTVG_BLEND_SRC_OVER;
    ctrl.src_alpha_mode = ARTVG_ALPHA_MIXED;
    ctrl.src_global_alpha = LV_OPA_MIX2(dsc_opa, stops_opa);

    int32_t coords_offset_x = coords.x1 - draw_area.x1;
    int32_t coords_offset_y = coords.y1 - draw_area.y1;

    artvg_gradient_t gradient = {0};
    /* Vector draw: HW ignores color alpha — pass 255. */
    lv_artvg_gradient_init(&gradient, &dsc->grad, dsc->color,
                           coords_offset_x, coords_offset_y,
                           lv_area_get_width(&coords), lv_area_get_height(&coords),
                           LV_OPA_COVER);

    artvg_vector_ctl_t vector = lv_artvg_vctl_init(ARTVG_FILL_NON_ZERO);

    artvg_matrix_t matrix;
    lv_artvg_matrix_init_translate(&matrix, -draw_area.x1, -draw_area.y1);

    artvg_error_t err = artvg_draw_path(vg, &target, lpath->path, &matrix,
                                        &ctrl, &gradient, &vector);
    if(err != ARTVG_SUCCESS)
        LV_LOG_ERROR("artvg_draw_path failed: %d", err);

    lv_artvg_path_flush_and_cache(vg, artvg_unit->resource_cache, lpath);
    lv_artvg_mpp_buf_deinit(&target);
}

#endif /* LV_USE_DRAW_ARTVG_TRIANGLE */
#endif /* LV_USE_DRAW_ARTVG */
