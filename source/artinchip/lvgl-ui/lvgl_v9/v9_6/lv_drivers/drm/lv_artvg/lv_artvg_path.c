/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  ZeQuan Liang <zequan.liang@artinchip.com>
 */

#include "lv_artvg_path.h"

#if LV_USE_DRAW_ARTVG

lv_artvg_path_t *lv_artvg_path_create(artvg_t *vg)
{
    if(!vg) {
        LV_LOG_ERROR("artvg device is NULL");
        return NULL;
    }

    lv_artvg_path_t *lpath = lv_malloc(sizeof(lv_artvg_path_t));
    if(!lpath) {
        LV_LOG_ERROR("Failed to allocate lv_artvg_path_t");
        return NULL;
    }

    lpath->vg = vg;
    lpath->path = artvg_path_allocate(vg);

    if(!lpath->path) {
        LV_LOG_ERROR("Failed to allocate artvg_path");
        lv_free(lpath);
        return NULL;
    }

    return lpath;
}

void lv_artvg_path_destroy(lv_artvg_path_t *lpath)
{
    if(!lpath) return;

    artvg_t *vg = lpath->vg;

    if(lpath->path && vg) {
        artvg_path_free(vg, lpath->path);
    }
    lv_free(lpath);
}

void lv_artvg_path_move_to(lv_artvg_path_t *lpath, float x, float y)
{
    LV_ASSERT_NULL(lpath);
    LV_ASSERT_NULL(lpath->path);

    artvg_path_move_to(lpath->vg, lpath->path, x, y);
}

void lv_artvg_path_line_to(lv_artvg_path_t *lpath, float x, float y)
{
    LV_ASSERT_NULL(lpath);
    LV_ASSERT_NULL(lpath->path);

    artvg_path_line_to(lpath->vg, lpath->path, x, y);
}

void lv_artvg_path_quad_to(lv_artvg_path_t *lpath, float cx, float cy, float x, float y)
{
    LV_ASSERT_NULL(lpath);
    LV_ASSERT_NULL(lpath->path);

    artvg_path_quad_to(lpath->vg, lpath->path, cx, cy, x, y);
}

void lv_artvg_path_cubic_to(lv_artvg_path_t *lpath,
                            float c0x, float c0y,
                            float c1x, float c1y,
                            float x, float y)
{
    LV_ASSERT_NULL(lpath);
    LV_ASSERT_NULL(lpath->path);

    artvg_path_cubic_to(lpath->vg, lpath->path, c0x, c0y, c1x, c1y, x, y);
}

void lv_artvg_path_append_rect(lv_artvg_path_t *lpath,
                               float x, float y,
                               float w, float h,
                               float r)
{
    LV_ASSERT_NULL(lpath);
    LV_ASSERT_NULL(lpath->path);

    artvg_t *vg = lpath->vg;
    artvg_path_t *path = lpath->path;

    const float half_w = w / 2.0f;
    const float half_h = h / 2.0f;
    const float r_max = LV_MIN(half_w, half_h);
    if(r > r_max) r = r_max;

    if(r <= 0) {
        artvg_path_move_to(vg, path, x, y);
        artvg_path_line_to(vg, path, x + w, y);
        artvg_path_line_to(vg, path, x + w, y + h);
        artvg_path_line_to(vg, path, x, y + h);
        artvg_path_line_to(vg, path, x, y);
        return;
    }

    if(math_equal(r, half_w) && math_equal(r, half_h)) {
        lv_artvg_path_append_circle(lpath, x + half_w, y + half_h, r, r);
        return;
    }

    float offset = r * PATH_ARC_MAGIC;
    float x2 = x + w, y2 = y + h;

    /* Rounded rectangle case */
    artvg_path_move_to(vg, path, x + r, y);

    artvg_path_line_to(vg, path, x2 - r, y);
    artvg_path_cubic_to(vg, path,
                        x2 - r + offset, y,
                        x2, y + r - offset,
                        x2, y + r);

    artvg_path_line_to(vg, path, x2, y2 - r);
    artvg_path_cubic_to(vg, path,
                        x2, y2 - r + offset,
                        x2 - r + offset, y2,
                        x2 - r, y2);

    artvg_path_line_to(vg, path, x + r, y2);
    artvg_path_cubic_to(vg, path,
                        x + r - offset, y2,
                        x, y2 - r + offset,
                        x, y2 - r);

    artvg_path_line_to(vg, path, x, y + r);
    artvg_path_cubic_to(vg, path,
                        x, y + r - offset,
                        x + r - offset, y,
                        x + r, y);
}

void lv_artvg_path_append_circle(lv_artvg_path_t *lpath,
                                 float cx, float cy,
                                 float rx, float ry)
{
    LV_ASSERT_NULL(lpath);
    LV_ASSERT_NULL(lpath->path);

    artvg_t *vg = lpath->vg;
    artvg_path_t *path = lpath->path;

    /* https://learn.microsoft.com/zh-cn/xamarin/xamarin-forms/user-interface/graphics/skiasharp/curves/beziers */
    const float kappa = 0.552284f;
    float rx_kappa = rx * kappa;
    float ry_kappa = ry * kappa;

    artvg_path_move_to(vg, path, cx, cy - ry);

    artvg_path_cubic_to(vg, path,
                        cx + rx_kappa, cy - ry,
                        cx + rx, cy - ry_kappa,
                        cx + rx, cy);

    artvg_path_cubic_to(vg, path,
                        cx + rx, cy + ry_kappa,
                        cx + rx_kappa, cy + ry,
                        cx, cy + ry);

    artvg_path_cubic_to(vg, path,
                        cx - rx_kappa, cy + ry,
                        cx - rx, cy + ry_kappa,
                        cx - rx, cy);

    artvg_path_cubic_to(vg, path,
                        cx - rx, cy - ry_kappa,
                        cx - rx_kappa, cy - ry,
                        cx, cy - ry);
}

void lv_artvg_path_finish(lv_artvg_path_t *lpath)
{
    LV_ASSERT_NULL(lpath);
    LV_ASSERT_NULL(lpath->path);

    artvg_path_finish(lpath->vg, lpath->path);
}

void lv_artvg_path_append_arc_right_angle(lv_artvg_path_t *lpath,
                                          float start_x, float start_y,
                                          float center_x, float center_y,
                                          float end_x, float end_y)
{
    LV_ASSERT_NULL(lpath);
    LV_ASSERT_NULL(lpath->path);

    artvg_t *vg = lpath->vg;
    artvg_path_t *path = lpath->path;

    float dx1 = center_x - start_x;
    float dy1 = center_y - start_y;
    float dx2 = end_x - center_x;
    float dy2 = end_y - center_y;

    float cross = dx1 * dy2 - dx2 * dy1;
    float c = SIGN(cross) * PATH_ARC_MAGIC;

    artvg_path_cubic_to(vg, path,
                        start_x - c * dy1, start_y + c * dx1,
                        end_x - c * dy2, end_y + c * dx2,
                        end_x, end_y);
}

void lv_artvg_path_append_arc(lv_artvg_path_t *lpath,
                              float cx, float cy,
                              float radius,
                              float start_angle,
                              float sweep,
                              bool pie)
{
    LV_ASSERT_NULL(lpath);
    LV_ASSERT_NULL(lpath->path);

    artvg_t *vg = lpath->vg;
    artvg_path_t *path = lpath->path;

    if(sweep >= 360.0f || sweep <= -360.0f) {
        lv_artvg_path_append_circle(lpath, cx, cy, radius, radius);
        return;
    }

    float start_rad = MATH_RADIANS(start_angle);
    float sweep_rad = MATH_RADIANS(sweep);

    int n_curves = (int)ceilf(MATH_FABSF(sweep_rad / MATH_HALF_PI));
    float sweep_sign = sweep_rad < 0 ? -1.0f : 1.0f;

    float fract = fmodf(MATH_FABSF(sweep_rad), MATH_HALF_PI);
    if (math_zero(fract)) {
        fract = MATH_HALF_PI;
    }
    fract *= sweep_sign;

    float start_x = radius * MATH_COSF(start_rad);
    float start_y = radius * MATH_SINF(start_rad);

    if(pie) {
        artvg_path_move_to(vg, path, cx, cy);
        artvg_path_line_to(vg, path, start_x + cx, start_y + cy);
    }

    for(int i = 0; i < n_curves; ++i) {
        float end_angle = start_rad + ((i != n_curves - 1) ? MATH_HALF_PI * sweep_sign : fract);

        float end_x = radius * MATH_COSF(end_angle);
        float end_y = radius * MATH_SINF(end_angle);

        /* variables needed to calculate bezier control points */

        /** get bezier control points using article:
         * (http://itc.ktu.lt/index.php/ITC/article/view/11812/6479)
         */
        float ax = start_x;
        float ay = start_y;
        float bx = end_x;
        float by = end_y;
        float q1 = ax * ax + ay * ay;
        float q2 = ax * bx + ay * by + q1;
        float k2 = (4.0f / 3.0f) * ((MATH_SQRTF(2.0f * q1 * q2) - q2) / (ax * by - ay * bx));

        start_x = end_x;
        start_y = end_y;

        end_x += cx;
        end_y += cy;

        float ctrl1_x = ax - k2 * ay + cx;
        float ctrl1_y = ay + k2 * ax + cy;
        float ctrl2_x = bx + k2 * by + cx;
        float ctrl2_y = by - k2 * bx + cy;

        artvg_path_cubic_to(vg, path, ctrl1_x, ctrl1_y, ctrl2_x, ctrl2_y, end_x, end_y);

        start_rad = end_angle;
    }

    if(pie) {
        artvg_path_line_to(vg, path, cx, cy);
    }
}

#endif /* LV_USE_DRAW_ARTVG */
