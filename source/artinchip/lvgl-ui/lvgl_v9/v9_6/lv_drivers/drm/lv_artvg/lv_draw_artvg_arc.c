/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  ZeQuan Liang <zequan.liang@artinchip.com>
 */

#include "lv_draw_artvg.h"
#include "src/draw/lv_draw_image_private.h"
#include "src/image/lv_image_decoder_private.h"
#include <math.h>
#if LV_USE_DRAW_ARTVG
#if LV_USE_DRAW_ARTVG_ARC

static void draw_arc_with_image(lv_draw_task_t *t, lv_artvg_path_t *lpath,
                                const lv_draw_arc_dsc_t *dsc, const lv_area_t *clip,
                                artvg_fill_rule_t fill_rule);

void lv_draw_artvg_arc(lv_draw_task_t *t, const lv_draw_arc_dsc_t *dsc,
                       const lv_area_t *coords)
{
    lv_draw_artvg_unit_t *artvg_unit = (lv_draw_artvg_unit_t *)t->draw_unit;
    artvg_t *vg = artvg_unit->vg;
    if(!vg) {
        LV_LOG_ERROR("artvg device is NULL");
        return;
    }

    lv_area_t draw_area;
    if(!_lv_area_intersect(&draw_area, coords, &t->clip_area))
        return;

    float start_angle = dsc->start_angle;
    float end_angle = dsc->end_angle;
    float sweep_angle = end_angle - start_angle;

    while(sweep_angle < 0)
        sweep_angle += 360;

    while(sweep_angle > 360)
        sweep_angle -= 360;

    if(math_zero(sweep_angle)) {
        return;
    }

    lv_artvg_path_t *lpath = lv_artvg_path_create(vg);
    if(!lpath) {
        LV_LOG_ERROR("Failed to create artvg path");
        return;
    }

    float radius_out = dsc->radius;
    float radius_in = dsc->radius - dsc->width;
    float cx = dsc->center.x;
    float cy = dsc->center.y;

    artvg_fill_rule_t fill_rule = ARTVG_FILL_NON_ZERO;

    if(math_equal(sweep_angle, 360)) {
        lv_artvg_path_append_circle(lpath, cx, cy, radius_out, radius_out);

        if(radius_in > 0)
            lv_artvg_path_append_circle(lpath, cx, cy, radius_in, radius_in);

        fill_rule = ARTVG_FILL_EVEN_ODD;
    } else {
        float start_angle_rad = MATH_RADIANS(start_angle);
        float end_angle_rad = MATH_RADIANS(end_angle);

        if(radius_in > 0) {
            float start_x = radius_out * MATH_COSF(start_angle_rad) + cx;
            float start_y = radius_out * MATH_SINF(start_angle_rad) + cy;
            float end_x = radius_in * MATH_COSF(end_angle_rad) + cx;
            float end_y = radius_in * MATH_SINF(end_angle_rad) + cy;

            lv_artvg_path_move_to(lpath, start_x, start_y);

            lv_artvg_path_append_arc(lpath, cx, cy, radius_out, start_angle, sweep_angle, false);

            lv_artvg_path_line_to(lpath, end_x, end_y);

            lv_artvg_path_append_arc(lpath, cx, cy, radius_in, end_angle, -sweep_angle, false);

            lv_artvg_path_line_to(lpath, start_x, start_y);
        } else {
            lv_artvg_path_append_arc(lpath, cx, cy, radius_out, start_angle, sweep_angle, true);
        }

        if(dsc->rounded && dsc->width > 0) {
            float round_radius = (radius_out > dsc->width) ?
                                  dsc->width / 2.0f : radius_out / 2.0f;
            float round_center = radius_out - round_radius;

            float rcx1 = cx + round_center * MATH_COSF(end_angle_rad);
            float rcy1 = cy + round_center * MATH_SINF(end_angle_rad);
            lv_artvg_path_append_circle(lpath, rcx1, rcy1, round_radius, round_radius);

            float rcx2 = cx + round_center * MATH_COSF(start_angle_rad);
            float rcy2 = cy + round_center * MATH_SINF(start_angle_rad);
            lv_artvg_path_append_circle(lpath, rcx2, rcy2, round_radius, round_radius);
        }
    }

    lv_artvg_path_finish(lpath);

    if(dsc->img_src) {
        draw_arc_with_image(t, lpath, dsc, &draw_area, fill_rule);
    } else {
        lv_layer_t *layer = t->target_layer;
        lv_draw_buf_t *draw_buf = layer->draw_buf;

        struct mpp_buf target = {0};
        if(lv_artvg_mpp_buf_init_layer(&target, draw_buf, &draw_area, &layer->buf_area) != 0) {
            LV_LOG_WARN("artvg task rejected: buffer is not DMA-BUF");
            lv_artvg_path_destroy(lpath);
            return;
        }

        /* Vector draw: HW generates A8 mask only. Color alpha is ignored. All opacity controlled by src_global_alpha. */
        artvg_ctrl_t ctrl = {0};
        ctrl.alpha_en = 1;
        ctrl.alpha_rules = ARTVG_BLEND_SRC_OVER;
        ctrl.src_alpha_mode = ARTVG_ALPHA_MIXED;
        ctrl.src_global_alpha = dsc->opa;

        artvg_gradient_t grad = {0};
        grad.count = 1;
        grad.colors[0] = lv_color_to_argb8888(dsc->color, LV_OPA_COVER);
        grad.stops[0] = 0.0f;

        artvg_vector_ctl_t vctl = lv_artvg_vctl_init(fill_rule);

        artvg_matrix_t matrix;
        lv_artvg_matrix_init_translate(&matrix, -draw_area.x1, -draw_area.y1);

        artvg_error_t err = artvg_draw_path(vg, &target, lpath->path, &matrix,
                                            &ctrl, &grad, &vctl);
        if(err != ARTVG_SUCCESS)
            LV_LOG_ERROR("artvg_draw_path failed: %d", err);

        lv_artvg_path_flush_and_cache(vg, artvg_unit->resource_cache, lpath);
        lv_artvg_mpp_buf_deinit(&target);
    }

}

static void draw_arc_with_image(lv_draw_task_t *t, lv_artvg_path_t *lpath,
                                const lv_draw_arc_dsc_t *dsc, const lv_area_t *clip,
                                artvg_fill_rule_t fill_rule)
{
    lv_draw_artvg_unit_t *unit = (lv_draw_artvg_unit_t *)t->draw_unit;
    artvg_t *vg = unit->vg;
    lv_layer_t *layer = t->target_layer;
    lv_draw_buf_t *draw_buf = layer->draw_buf;

    lv_image_decoder_dsc_t decoder_dsc;
    lv_result_t decode_res = lv_image_decoder_open(&decoder_dsc, dsc->img_src, NULL);
    if(decode_res != LV_RESULT_OK) {
        LV_LOG_ERROR("Failed to decode arc image source");
        lv_artvg_path_destroy(lpath);
        return;
    }

    const lv_draw_buf_t *decoded = decoder_dsc.decoded;
    if(!decoded) {
        lv_image_decoder_close(&decoder_dsc);
        lv_artvg_path_destroy(lpath);
        return;
    }

    int32_t img_w = decoded->header.w;
    int32_t img_h = decoded->header.h;
    int32_t cx = dsc->center.x;
    int32_t cy = dsc->center.y;

    lv_area_t img_area;
    img_area.x1 = cx - img_w / 2;
    img_area.y1 = cy - img_h / 2;
    img_area.x2 = img_area.x1 + img_w - 1;
    img_area.y2 = img_area.y1 + img_h - 1;

    lv_area_t mask_area;
    if(!_lv_area_intersect(&mask_area, clip, &img_area)) {
        lv_image_decoder_close(&decoder_dsc);
        lv_artvg_path_destroy(lpath);
        return;
    }

    int32_t mask_w = lv_area_get_width(&mask_area);
    int32_t mask_h = lv_area_get_height(&mask_area);

    struct mpp_buf *mask_buf = artvg_allocate(vg, mask_w, mask_h, MPP_FMT_A8);
    if(!mask_buf) {
        LV_LOG_ERROR("Failed to allocate A8 mask buffer");
        lv_image_decoder_close(&decoder_dsc);
        lv_artvg_path_destroy(lpath);
        return;
    }

    artvg_matrix_t mask_matrix;
    artvg_matrix_identity(&mask_matrix);
    artvg_matrix_translate(-mask_area.x1, -mask_area.y1, &mask_matrix);

    artvg_gradient_t mask_grad = {0};
    mask_grad.count = 1;
    mask_grad.colors[0] = 0xFFFFFFFF;
    mask_grad.stops[0] = 0.0f;

    artvg_vector_ctl_t vector_ctl = lv_artvg_vctl_init(fill_rule);

    artvg_error_t err = artvg_draw_path(vg, mask_buf, lpath->path,
                          &mask_matrix, NULL, &mask_grad, &vector_ctl);
    if(err != ARTVG_SUCCESS) {
        LV_LOG_ERROR("artvg_draw_path to mask failed: %d", err);
        artvg_free(vg, mask_buf);
        lv_image_decoder_close(&decoder_dsc);
        lv_artvg_path_destroy(lpath);
        return;
    }

    artvg_flush(vg);

    struct mpp_buf src = {0};
    struct mpp_buf target = {0};
    if(lv_artvg_mpp_buf_init(&src, decoded) != 0) {
        LV_LOG_WARN("artvg task rejected: buffer is not DMA-BUF");
        goto flush_done;
    }

    src.crop_en = 1;
    src.crop.x = mask_area.x1 - img_area.x1;
    src.crop.y = mask_area.y1 - img_area.y1;
    src.crop.width = mask_w;
    src.crop.height = mask_h;

    mask_buf->crop_en = 1;
    mask_buf->crop.x = 0;
    mask_buf->crop.y = 0;
    mask_buf->crop.width = mask_w;
    mask_buf->crop.height = mask_h;

    if(lv_artvg_mpp_buf_init_layer(&target, draw_buf, &mask_area, &layer->buf_area) != 0) {
        LV_LOG_WARN("artvg task rejected: buffer is not DMA-BUF");
        goto flush_done;
    }

    artvg_ctrl_t blit_ctrl = {0};
    blit_ctrl.alpha_en = 1;
    blit_ctrl.alpha_rules = ARTVG_BLEND_SRC_OVER;
    blit_ctrl.src_global_alpha = dsc->opa;
    blit_ctrl.src_alpha_mode = ARTVG_ALPHA_MIXED;

    artvg_blit_ctl_t blit_ctl = {0};
    blit_ctl.rotate = ARTVG_ROTATE_0;
    blit_ctl.mirror = ARTVG_MIRROR_NONE;

    err = artvg_blit(vg, &src, &target, mask_buf, &blit_ctrl, &blit_ctl);
    if(err != ARTVG_SUCCESS) {
        LV_LOG_ERROR("artvg_blit failed: %d", err);
    }

    artvg_flush(vg);

flush_done:
    {}
#if !LV_USE_DRAW_ARTVG_SYNC
    uint32_t batch_id;
    artvg_get_flush_batch(vg, &batch_id);
    lv_image_decoder_dsc_t *decoder_dsc_ptr = (lv_image_decoder_dsc_t *)lv_malloc(sizeof(lv_image_decoder_dsc_t));
    lv_memcpy(decoder_dsc_ptr, &decoder_dsc, sizeof(lv_image_decoder_dsc_t));

    lv_artvg_cache_add(unit->resource_cache, mask_buf, batch_id, lv_artvg_mask_image_destory_cb, vg);
    lv_artvg_cache_add(unit->resource_cache, decoder_dsc_ptr, batch_id, lv_artvg_cache_image_decoder_close_cb, NULL);
    lv_artvg_cache_add(unit->resource_cache, lpath, batch_id, lv_artvg_cache_path_destory_cb, NULL);
#else
    artvg_wait_finish(vg);

    artvg_free(vg, mask_buf);
    lv_image_decoder_close(&decoder_dsc);
    lv_artvg_path_destroy(lpath);
#endif
    lv_artvg_mpp_buf_deinit(&src);
    lv_artvg_mpp_buf_deinit(&target);
}

#endif /* LV_USE_DRAW_ARTVG_ARC */
#endif /* LV_USE_DRAW_ARTVG */
