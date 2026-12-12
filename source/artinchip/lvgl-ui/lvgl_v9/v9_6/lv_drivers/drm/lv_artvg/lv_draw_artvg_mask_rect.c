/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  ZeQuan Liang <zequan.liang@artinchip.com>
 */

#include "lv_draw_artvg.h"

#if LV_USE_DRAW_ARTVG
#if LV_USE_DRAW_ARTVG_MASK_RECT

void lv_draw_artvg_mask_rect(lv_draw_task_t *t, const lv_draw_mask_rect_dsc_t *dsc,
                              const lv_area_t *coords)
{
    lv_area_t draw_area;
    if(!_lv_area_intersect(&draw_area, &dsc->area, &t->clip_area))
        return;

    lv_draw_artvg_unit_t *unit = (lv_draw_artvg_unit_t *)t->draw_unit;
    artvg_t *vg = unit->vg;
    if(!vg) {
        LV_LOG_WARN("artvg device is NULL");
        return;
    }

    lv_layer_t *layer = t->target_layer;
    lv_draw_buf_t *draw_buf = layer->draw_buf;

    lv_area_t render_area;
    if(!_lv_area_intersect(&render_area, &t->clip_area, &layer->buf_area))
        return;

    const lv_area_t *crop_area;
    if(dsc->keep_outside)
        crop_area = &draw_area;
    else
        crop_area = &render_area;

    struct mpp_buf target;
    if(lv_artvg_mpp_buf_init_layer(&target, draw_buf, crop_area, &layer->buf_area) != 0) {
        LV_LOG_WARN("artvg task rejected: buffer is not DMA-BUF");
        return;
    }

    artvg_ctrl_t ctrl = {0};
    ctrl.alpha_en = 1;
    ctrl.alpha_rules = ARTVG_BLEND_DST_IN;

    lv_artvg_path_t *lpath = lv_artvg_path_create(vg);
    if(!lpath) {
        LV_LOG_WARN("Failed to create artvg path");
        return;
    }

    artvg_gradient_t gradient = {0};
    gradient.count = 1;
    gradient.colors[0] = 0xFFFFFFFF;
    gradient.stops[0] = 0.0f;

    lv_artvg_path_append_rect(lpath,
                              (float)dsc->area.x1, (float)dsc->area.y1,
                              (float)lv_area_get_width(&dsc->area),
                              (float)lv_area_get_height(&dsc->area),
                              (float)dsc->radius);

    lv_artvg_path_finish(lpath);

    artvg_vector_ctl_t vctl = lv_artvg_vctl_init(ARTVG_FILL_NON_ZERO);

    artvg_matrix_t matrix;
    lv_artvg_matrix_init_translate(&matrix, -crop_area->x1, -crop_area->y1);

    artvg_error_t err = artvg_draw_path(vg, &target, lpath->path, &matrix,
                                        &ctrl, &gradient, &vctl);
    if(err != ARTVG_SUCCESS) {
        LV_LOG_WARN("artvg_draw_path failed: %d", err);
        lv_artvg_path_destroy(lpath);
        return;
    }

    lv_artvg_path_flush_and_cache(vg, unit->resource_cache, lpath);
    lv_artvg_mpp_buf_deinit(&target);
}
#endif /* LV_USE_DRAW_ARTVG_MASK_RECT */
#endif /* LV_USE_DRAW_ARTVG */
