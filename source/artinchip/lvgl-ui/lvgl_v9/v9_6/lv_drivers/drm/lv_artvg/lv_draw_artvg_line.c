/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  ZeQuan Liang <zequan.liang@artinchip.com>
 */

#include "lv_draw_artvg.h"
#if LV_USE_DRAW_ARTVG
#if LV_USE_DRAW_ARTVG_LINE

#define SQ(x) ((x) * (x))

#ifndef MATH_PI
#define MATH_PI  3.14159265358979f
#endif

static inline float math_fast_inv_sqrtf(float number);

void lv_draw_artvg_line(lv_draw_task_t *t, const lv_draw_line_dsc_t *dsc)
{
    float p1_x = dsc->p1.x;
    float p1_y = dsc->p1.y;
    float p2_x = dsc->p2.x;
    float p2_y = dsc->p2.y;

    if(p1_x == p2_x && p1_y == p2_y)
        return;

    float half_w = dsc->width * 0.5f;

    lv_area_t rel_clip_area;
    rel_clip_area.x1 = (int32_t)(LV_MIN(p1_x, p2_x) - half_w);
    rel_clip_area.x2 = (int32_t)(LV_MAX(p1_x, p2_x) + half_w);
    rel_clip_area.y1 = (int32_t)(LV_MIN(p1_y, p2_y) - half_w);
    rel_clip_area.y2 = (int32_t)(LV_MAX(p1_y, p2_y) + half_w);

    lv_area_t draw_area;
    if(!_lv_area_intersect(&draw_area, &rel_clip_area, &t->clip_area))
        return;

    lv_draw_artvg_unit_t *artvg_unit = (lv_draw_artvg_unit_t *)t->draw_unit;
    artvg_t *vg = artvg_unit->vg;
    if(!vg) {
        LV_LOG_ERROR("artvg device is NULL");
        return;
    }

    int32_t dash_width = dsc->dash_width;
    int32_t dash_gap   = dsc->dash_gap;
    int32_t dash_l     = dash_width + dash_gap;

    float dx     = p2_x - p1_x;
    float dy     = p2_y - p1_y;
    float inv_dl = math_fast_inv_sqrtf(SQ(dx) + SQ(dy));
    float w_dx   = dsc->width * dy * inv_dl;
    float w_dy   = dsc->width * dx * inv_dl;
    float w2_dx  = w_dx / 2;
    float w2_dy  = w_dy / 2;

    int32_t ndash = 0;
    if(dash_width && dash_l * inv_dl < 1.0f) {
        ndash = (int32_t)((1.0f / inv_dl + dash_l - 1) / dash_l);
    }

    lv_artvg_path_t *lpath = lv_artvg_path_create(vg);
    if(!lpath) {
        LV_LOG_ERROR("Failed to create artvg path");
        return;
    }

    /* head corner points */
    float head_start_x = p1_x + w2_dx;
    float head_start_y = p1_y - w2_dy;
    float head_end_x   = p1_x - w2_dx;
    float head_end_y   = p1_y + w2_dy;

    /* tail corner points */
    float tail_start_x = p2_x - w2_dx;
    float tail_start_y = p2_y + w2_dy;
    float tail_end_x   = p2_x + w2_dx;
    float tail_end_y   = p2_y - w2_dy;

    /*
          head_start        tail_end
              *-----------------*
             /|                 |\
            / |                 | \
    arc_c *(  *p1             p2*  )* arc_c
            \ |                 | /
             \|                 |/
              *-----------------*
          head_end          tail_start
    */

    /* move to start point */
    lv_artvg_path_move_to(lpath, head_start_x, head_start_y);

    if(dsc->round_start) {
        float arc_cx = p1_x - w2_dy;
        float arc_cy = p1_y - w2_dx;

        /* draw line head */
        lv_artvg_path_append_arc_right_angle(lpath,
                                             head_start_x, head_start_y,
                                             p1_x, p1_y,
                                             arc_cx, arc_cy);

        /* end 90deg arc */
        lv_artvg_path_append_arc_right_angle(lpath,
                                             arc_cx, arc_cy,
                                             p1_x, p1_y,
                                             head_end_x, head_end_y);
    }
    else {
        lv_artvg_path_line_to(lpath, head_end_x, head_end_y);
    }

    /* draw line body */
    lv_artvg_path_line_to(lpath, tail_start_x, tail_start_y);

    if(dsc->round_end) {
        float arc_cx = p2_x + w2_dy;
        float arc_cy = p2_y + w2_dx;
        lv_artvg_path_append_arc_right_angle(lpath,
                                             tail_start_x, tail_start_y,
                                             p2_x, p2_y,
                                             arc_cx, arc_cy);
        lv_artvg_path_append_arc_right_angle(lpath,
                                             arc_cx, arc_cy,
                                             p2_x, p2_y,
                                             tail_end_x, tail_end_y);
    }
    else {
        lv_artvg_path_line_to(lpath, tail_end_x, tail_end_y);
    }

    lv_artvg_path_line_to(lpath, head_start_x, head_start_y);

    /* dash gap sub-paths (EVEN_ODD will "punch out" the gaps) */
    for(int32_t i = 0; i < ndash; i++) {
        float start_x = p1_x - w2_dx + dx * (i * dash_l + dash_width) * inv_dl;
        float start_y = p1_y + w2_dy + dy * (i * dash_l + dash_width) * inv_dl;

        lv_artvg_path_move_to(lpath, start_x, start_y);
        lv_artvg_path_line_to(lpath,
                              p1_x + w2_dx + dx * (i * dash_l + dash_width) * inv_dl,
                              p1_y - w2_dy + dy * (i * dash_l + dash_width) * inv_dl);
        lv_artvg_path_line_to(lpath,
                              p1_x + w2_dx + dx * (i + 1) * dash_l * inv_dl,
                              p1_y - w2_dy + dy * (i + 1) * dash_l * inv_dl);
        lv_artvg_path_line_to(lpath,
                              p1_x - w2_dx + dx * (i + 1) * dash_l * inv_dl,
                              p1_y + w2_dy + dy * (i + 1) * dash_l * inv_dl);
        lv_artvg_path_line_to(lpath, start_x, start_y);
    }

    lv_artvg_path_finish(lpath);

    /* Build target mpp_buf */
    lv_layer_t *layer = t->target_layer;
    lv_draw_buf_t *draw_buf = layer->draw_buf;

    struct mpp_buf target;
    if(lv_artvg_mpp_buf_init_layer(&target, draw_buf, &draw_area, &layer->buf_area) != 0) {
        LV_LOG_WARN("artvg task rejected: buffer is not DMA-BUF");
        lv_artvg_path_destroy(lpath);
        return;
    }

    /* Vector draw: HW generates A8 mask only. Color alpha is ignored. All opacity controlled by src_global_alpha. */
    artvg_ctrl_t ctrl = {0};
    ctrl.alpha_en = 1;
    ctrl.src_global_alpha = dsc->opa;
    ctrl.src_alpha_mode = ARTVG_ALPHA_MIXED;
    ctrl.alpha_rules = ARTVG_BLEND_SRC_OVER;

    artvg_gradient_t grad = {0};
    grad.count     = 1;
    grad.colors[0] = lv_color_to_argb8888(dsc->color, LV_OPA_COVER);
    grad.stops[0]  = 0.0f;

    artvg_vector_ctl_t vctl = lv_artvg_vctl_init(ARTVG_FILL_EVEN_ODD);

    artvg_matrix_t matrix;
    lv_artvg_matrix_init_translate(&matrix, -draw_area.x1, -draw_area.y1);

    artvg_error_t err = artvg_draw_path(vg, &target, lpath->path, &matrix, &ctrl, &grad, &vctl);
    if(err != ARTVG_SUCCESS) {
        LV_LOG_ERROR("artvg_draw_path failed: %d", err);
    }

    lv_artvg_path_flush_and_cache(vg, artvg_unit->resource_cache, lpath);
    lv_artvg_mpp_buf_deinit(&target);
}

/**********************
 *   STATIC FUNCTIONS
 **********************/

/* Fast inverse square root (Quake III algorithm) */
static inline float math_fast_inv_sqrtf(float number)
{
    /* From https://en.wikipedia.org/wiki/Fast_inverse_square_root#Avoiding_undefined_behavior */
    union {
        float   f;
        int32_t i;
    } conv = { .f = number };
    conv.i  = 0x5f3759df - (conv.i >> 1);
    conv.f *= 1.5f - (number * 0.5f * conv.f * conv.f);
    return conv.f;
}

#endif /* LV_USE_DRAW_ARTVG_LINE */
#endif /* LV_USE_DRAW_ARTVG */
