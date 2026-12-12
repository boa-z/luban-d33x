/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  ZeQuan Liang <zequan.liang@artinchip.com>
 */

#include "lv_draw_artvg.h"
#include <math.h>

#if LV_USE_DRAW_ARTVG
#if LV_USE_DRAW_ARTVG_BORDER

#define HAS_BORDER_SIDE(dsc_side, side) (((dsc_side) & (side)) == (side))

#ifndef MATH_PI
#define MATH_PI  3.14159265358979f
#endif

void lv_draw_artvg_border(lv_draw_task_t *t, const lv_draw_border_dsc_t *dsc,
                           const lv_area_t *coords)
{
    lv_area_t draw_area;
    if(!_lv_area_intersect(&draw_area, coords, &t->clip_area))
        return;

    lv_draw_artvg_unit_t *unit = (lv_draw_artvg_unit_t *)t->draw_unit;
    artvg_t *vg = unit->vg;
    if(!vg) {
        LV_LOG_WARN("artvg device is NULL");
        return;
    }

    lv_layer_t *layer = t->target_layer;
    lv_draw_buf_t *draw_buf = layer->draw_buf;

    struct mpp_buf target;
    if(lv_artvg_mpp_buf_init_layer(&target, draw_buf, &draw_area, &layer->buf_area) != 0) {
        LV_LOG_WARN("artvg task rejected: buffer is not DMA-BUF");
        return;
    }

    artvg_gradient_t gradient = {0};
    gradient.count = 1;
    gradient.colors[0] = lv_color_to_argb8888(dsc->color, LV_OPA_COVER);
    gradient.stops[0] = 0.0f;

    /* Vector draw: HW generates A8 mask only. Color alpha is ignored. All opacity controlled by src_global_alpha. */
    artvg_ctrl_t ctrl = {0};
    ctrl.alpha_en = 1;
    ctrl.src_global_alpha = dsc->opa;
    ctrl.alpha_rules = ARTVG_BLEND_SRC_OVER;
    ctrl.src_alpha_mode = ARTVG_ALPHA_MIXED;

    const int32_t w = lv_area_get_width(coords);
    const int32_t h = lv_area_get_height(coords);
    const float x = (float)coords->x1;
    const float y = (float)coords->y1;
    const int32_t bw = dsc->width;

    float rout = (float)dsc->radius;
    if(rout > 0) {
        float r_short = LV_MIN(w, h) / 2.0f;
        if(rout > r_short) rout = r_short;
    }

    const float half_w = w / 2.0f;
    const float half_h = h / 2.0f;
    const float border_w_max = LV_MIN(half_w, half_h);
    const float r_in = rout - bw;

    lv_artvg_path_t *lpath = lv_artvg_path_create(vg);
    if(!lpath) {
        LV_LOG_WARN("Failed to create artvg path");
        return;
    }

    artvg_fill_rule_t fill_rule;

    /* Case A: border fills the whole rect */
    if(bw >= border_w_max) {
        lv_artvg_path_append_rect(lpath, x, y, w, h, rout);
        fill_rule = ARTVG_FILL_EVEN_ODD;
    }
    /* Case B: full border — outer + inner rects, even-odd cuts hole */
    else if(dsc->side == LV_BORDER_SIDE_FULL) {
        lv_artvg_path_append_rect(lpath, x, y, w, h, rout);
        lv_artvg_path_append_rect(lpath, x + bw, y + bw, w - bw * 2, h - bw * 2,
                                   r_in < 0.0f ? 0.0f : r_in);
        fill_rule = ARTVG_FILL_EVEN_ODD;
    }
    /* Case C: no radius, partial sides — outer + offset inner, even-odd */
    else if(dsc->radius <= 0) {
        lv_artvg_path_append_rect(lpath, x, y, w, h, 0.0f);

        int32_t x_off = 0, y_off = 0, w_in = w, h_in = h;
        if(dsc->side & LV_BORDER_SIDE_TOP)    { y_off += bw; h_in -= bw; }
        if(dsc->side & LV_BORDER_SIDE_LEFT)   { x_off += bw; w_in -= bw; }
        if(dsc->side & LV_BORDER_SIDE_BOTTOM) { h_in -= bw; }
        if(dsc->side & LV_BORDER_SIDE_RIGHT)  { w_in -= bw; }

        lv_artvg_path_append_rect(lpath, x + x_off, y + y_off, w_in, h_in, 0.0f);
        fill_rule = ARTVG_FILL_EVEN_ODD;
    }
    else {
        /* Cases D & E: partial sides with rounded corners — sub-path geometry */
        const float c1_x = x + rout,     c1_y = y + rout;
        const float c2_x = x + w - rout, c2_y = c1_y;
        const float c3_x = c2_x,         c3_y = y + h - rout;
        const float c4_x = c1_x,         c4_y = c3_y;

        if(r_in <= 0.0f) {
            /* Case D: bw >= rout — 16 key points */
            const float p1_x = x,             p1_y = y + bw;
            const float p2_x = x,             p2_y = y + rout;
            const float p3_x = x + rout,      p3_y = y;
            const float p4_x = x + bw,        p4_y = y;

            const float p5_x = x + w - bw,    p5_y = y;
            const float p6_x = x + w - rout,  p6_y = y;
            const float p7_x = x + w,         p7_y = y + rout;
            const float p8_x = x + w,         p8_y = y + bw;

            const float p9_x = x + w,         p9_y = y + h - bw;
            const float p10_x = x + w,        p10_y = y + h - rout;
            const float p11_x = x + w - rout, p11_y = y + h;
            const float p12_x = x + w - bw,   p12_y = y + h;

            const float p13_x = x + bw,       p13_y = y + h;
            const float p14_x = x + rout,     p14_y = y + h;
            const float p15_x = x,            p15_y = y + h - rout;
            const float p16_x = x,            p16_y = y + h - bw;

            if(dsc->side & LV_BORDER_SIDE_BOTTOM) {
                lv_artvg_path_move_to(lpath, p16_x, p16_y);
                lv_artvg_path_line_to(lpath, p9_x, p9_y);
                lv_artvg_path_line_to(lpath, p10_x, p10_y);
                lv_artvg_path_append_arc_right_angle(lpath, p10_x, p10_y, c3_x, c3_y, p11_x, p11_y);
                lv_artvg_path_line_to(lpath, p14_x, p14_y);
                lv_artvg_path_append_arc_right_angle(lpath, p14_x, p14_y, c4_x, c4_y, p15_x, p15_y);
                lv_artvg_path_line_to(lpath, p16_x, p16_y);
            }

            if(dsc->side & LV_BORDER_SIDE_TOP) {
                lv_artvg_path_move_to(lpath, p1_x, p1_y);
                lv_artvg_path_line_to(lpath, p2_x, p2_y);
                lv_artvg_path_append_arc_right_angle(lpath, p2_x, p2_y, c1_x, c1_y, p3_x, p3_y);
                lv_artvg_path_line_to(lpath, p6_x, p6_y);
                lv_artvg_path_append_arc_right_angle(lpath, p6_x, p6_y, c2_x, c2_y, p7_x, p7_y);
                lv_artvg_path_line_to(lpath, p8_x, p8_y);
                lv_artvg_path_line_to(lpath, p1_x, p1_y);
            }

            if(dsc->side & LV_BORDER_SIDE_LEFT) {
                lv_artvg_path_move_to(lpath, p4_x, p4_y);
                lv_artvg_path_line_to(lpath, p13_x, p13_y);
                lv_artvg_path_line_to(lpath, p14_x, p14_y);
                lv_artvg_path_append_arc_right_angle(lpath, p14_x, p14_y, c4_x, c4_y, p15_x, p15_y);
                lv_artvg_path_line_to(lpath, p2_x, p2_y);
                lv_artvg_path_append_arc_right_angle(lpath, p2_x, p2_y, c1_x, c1_y, p3_x, p3_y);
                lv_artvg_path_line_to(lpath, p4_x, p4_y);
            }

            if(dsc->side & LV_BORDER_SIDE_RIGHT) {
                lv_artvg_path_move_to(lpath, p5_x, p5_y);
                lv_artvg_path_line_to(lpath, p6_x, p6_y);
                lv_artvg_path_append_arc_right_angle(lpath, p6_x, p6_y, c2_x, c2_y, p7_x, p7_y);
                lv_artvg_path_line_to(lpath, p10_x, p10_y);
                lv_artvg_path_append_arc_right_angle(lpath, p10_x, p10_y, c3_x, c3_y, p11_x, p11_y);
                lv_artvg_path_line_to(lpath, p12_x, p12_y);
                lv_artvg_path_line_to(lpath, p5_x, p5_y);
            }
        }
        else {
            /* Case E: bw < rout — 24 intersection points + corner pieces */
            const float offset      = sqrtf((2.0f * rout - bw) * bw);
            const float sweep_alpha = acosf(r_in / rout) * 180.0f / MATH_PI;
            const float sweep_beta  = 90.0f - sweep_alpha;

            const float p1_x = x + bw,              p1_y = y + rout;
            const float p2_x = x,                   p2_y = y + rout;
            const float p3_x = x + bw,              p3_y = y + rout - offset;
            const float p4_x = x + rout - offset,   p4_y = y + bw;
            const float p5_x = x + rout,             p5_y = y;
            const float p6_x = x + rout,             p6_y = y + bw;

            const float p7_x = x + w - rout,         p7_y = y + bw;
            const float p8_x = x + w - rout,         p8_y = y;
            const float p10_x = x + w - bw,          p10_y = y + rout - offset;
            const float p11_x = x + w,               p11_y = y + rout;
            const float p12_x = x + w - bw,          p12_y = y + rout;

            const float p13_x = x + w - bw,          p13_y = y + h - rout;
            const float p14_x = x + w,               p14_y = y + h - rout;
            const float p16_x = x + w - rout + offset, p16_y = y + h - bw;
            const float p17_x = x + w - rout,        p17_y = y + h;
            const float p18_x = x + w - rout,        p18_y = y + h - bw;

            const float p19_x = x + rout,            p19_y = y + h - bw;
            const float p20_x = x + rout,            p20_y = y + h;
            const float p21_x = x + rout - offset,   p21_y = y + h - bw;
            const float p22_x = x + bw,              p22_y = y + h - rout + offset;
            const float p23_x = x,                   p23_y = y + h - rout;
            const float p24_x = x + bw,              p24_y = y + h - rout;

            if(dsc->side & LV_BORDER_SIDE_BOTTOM) {
                lv_artvg_path_move_to(lpath, p21_x, p21_y);
                lv_artvg_path_line_to(lpath, p16_x, p16_y);
                lv_artvg_path_append_arc(lpath, c3_x, c3_y, rout, sweep_beta, sweep_alpha, false);
                lv_artvg_path_line_to(lpath, p20_x, p20_y);
                lv_artvg_path_append_arc(lpath, c4_x, c4_y, rout, 90.0f, sweep_alpha, false);
                lv_artvg_path_line_to(lpath, p21_x, p21_y);
            }

            if(dsc->side & LV_BORDER_SIDE_TOP) {
                lv_artvg_path_move_to(lpath, p4_x, p4_y);
                lv_artvg_path_append_arc(lpath, c1_x, c1_y, rout, 270.0f - sweep_alpha, sweep_alpha, false);
                lv_artvg_path_line_to(lpath, p8_x, p8_y);
                lv_artvg_path_append_arc(lpath, c2_x, c2_y, rout, 270.0f, sweep_alpha, false);
                lv_artvg_path_line_to(lpath, p4_x, p4_y);
            }

            if(dsc->side & LV_BORDER_SIDE_LEFT) {
                lv_artvg_path_move_to(lpath, p3_x, p3_y);
                lv_artvg_path_line_to(lpath, p22_x, p22_y);
                lv_artvg_path_append_arc(lpath, c4_x, c4_y, rout, 90.0f + sweep_beta, sweep_alpha, false);
                lv_artvg_path_line_to(lpath, p2_x, p2_y);
                lv_artvg_path_append_arc(lpath, c1_x, c1_y, rout, 180.0f, sweep_alpha, false);
                lv_artvg_path_line_to(lpath, p3_x, p3_y);
            }

            if(dsc->side & LV_BORDER_SIDE_RIGHT) {
                lv_artvg_path_move_to(lpath, p10_x, p10_y);
                lv_artvg_path_append_arc(lpath, c2_x, c2_y, rout, 270.0f + sweep_beta, sweep_alpha, false);
                lv_artvg_path_line_to(lpath, p14_x, p14_y);
                lv_artvg_path_append_arc(lpath, c3_x, c3_y, rout, 0.0f, sweep_alpha, false);
                lv_artvg_path_line_to(lpath, p10_x, p10_y);
            }

            /* Corner pieces where two adjacent sides meet */
            if(HAS_BORDER_SIDE(dsc->side, LV_BORDER_SIDE_TOP | LV_BORDER_SIDE_LEFT)) {
                lv_artvg_path_move_to(lpath, p2_x, p2_y);
                lv_artvg_path_append_arc_right_angle(lpath, p2_x, p2_y, c1_x, c1_y, p5_x, p5_y);
                lv_artvg_path_line_to(lpath, p6_x, p6_y);
                lv_artvg_path_append_arc_right_angle(lpath, p6_x, p6_y, c1_x, c1_y, p1_x, p1_y);
                lv_artvg_path_line_to(lpath, p2_x, p2_y);
            }

            if(HAS_BORDER_SIDE(dsc->side, LV_BORDER_SIDE_TOP | LV_BORDER_SIDE_RIGHT)) {
                lv_artvg_path_move_to(lpath, p8_x, p8_y);
                lv_artvg_path_append_arc_right_angle(lpath, p8_x, p8_y, c2_x, c2_y, p11_x, p11_y);
                lv_artvg_path_line_to(lpath, p12_x, p12_y);
                lv_artvg_path_append_arc_right_angle(lpath, p12_x, p12_y, c2_x, c2_y, p7_x, p7_y);
                lv_artvg_path_line_to(lpath, p8_x, p8_y);
            }

            if(HAS_BORDER_SIDE(dsc->side, LV_BORDER_SIDE_BOTTOM | LV_BORDER_SIDE_LEFT)) {
                lv_artvg_path_move_to(lpath, p20_x, p20_y);
                lv_artvg_path_append_arc_right_angle(lpath, p20_x, p20_y, c4_x, c4_y, p23_x, p23_y);
                lv_artvg_path_line_to(lpath, p24_x, p24_y);
                lv_artvg_path_append_arc_right_angle(lpath, p24_x, p24_y, c4_x, c4_y, p19_x, p19_y);
                lv_artvg_path_line_to(lpath, p20_x, p20_y);
            }

            if(HAS_BORDER_SIDE(dsc->side, LV_BORDER_SIDE_BOTTOM | LV_BORDER_SIDE_RIGHT)) {
                lv_artvg_path_move_to(lpath, p14_x, p14_y);
                lv_artvg_path_append_arc_right_angle(lpath, p14_x, p14_y, c3_x, c3_y, p17_x, p17_y);
                lv_artvg_path_line_to(lpath, p18_x, p18_y);
                lv_artvg_path_append_arc_right_angle(lpath, p18_x, p18_y, c3_x, c3_y, p13_x, p13_y);
                lv_artvg_path_line_to(lpath, p14_x, p14_y);
            }
        }

        fill_rule = ARTVG_FILL_NON_ZERO;
    }

    lv_artvg_path_finish(lpath);

    artvg_vector_ctl_t vctl = lv_artvg_vctl_init(fill_rule);
    artvg_matrix_t matrix;
    lv_artvg_matrix_init_translate(&matrix, -draw_area.x1, -draw_area.y1);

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

#endif /* LV_USE_DRAW_ARTVG_BORDER */
#endif /* LV_USE_DRAW_ARTVG */
