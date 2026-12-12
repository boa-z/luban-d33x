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
#include "aic_ui.h"
#include <float.h>

#if LV_USE_DRAW_ARTVG
#if LV_USE_DRAW_ARTVG_IMAGE

static void artvg_img_draw_core_internal(lv_draw_task_t *t, const lv_draw_image_dsc_t *draw_dsc,
                                         const lv_image_decoder_dsc_t *decoder_dsc, lv_draw_image_sup_t *sup,
                                         const lv_area_t *img_coords, const lv_area_t *clipped_img_area,
                                         struct mpp_buf *shared_mask, const lv_point_t *mask_offset);

static void configure_alpha_blend(artvg_ctrl_t *ctrl, const lv_draw_image_dsc_t *draw_dsc,
                                  const lv_draw_buf_t *decoded);

static void configure_recolor(artvg_ctrl_t *ctrl, const lv_draw_image_dsc_t *draw_dsc);

static void configure_colorkey(artvg_ctrl_t *ctrl, const lv_draw_image_dsc_t *draw_dsc);

static bool use_blit_path(const lv_draw_image_dsc_t *dsc);

static void build_blit_ctl(artvg_blit_ctl_t *ctl, const lv_draw_image_dsc_t *dsc);

static void draw_with_blit(artvg_t *vg, struct mpp_buf *src, struct mpp_buf *dst,
                           artvg_ctrl_t *ctrl,
                           const lv_draw_image_dsc_t *dsc,
                           const lv_area_t *img_coords,
                           lv_layer_t *layer, lv_draw_task_t *t,
                           struct mpp_buf *shared_mask, const lv_point_t *mask_offset);

static void draw_with_affine(artvg_t *vg, lv_draw_artvg_unit_t *unit,
                             struct mpp_buf *src, struct mpp_buf *dst,
                             artvg_ctrl_t *ctrl,
                             const lv_draw_image_dsc_t *dsc,
                             const lv_area_t *img_coords,
                             lv_layer_t *layer, lv_draw_task_t *t,
                             struct mpp_buf *shared_mask, const lv_point_t *mask_offset);

static struct mpp_buf *create_radius_mask(artvg_t *vg, const lv_draw_image_dsc_t *dsc,
                                          int32_t buf_w, int32_t buf_h,
                                          const lv_area_t *task_coords,
                                          lv_artvg_path_t **lpath_ptr);

static void build_lv_matrix(lv_matrix_t *matrix, const lv_draw_image_dsc_t *dsc);

static bool calc_blit_crop_with_transform(const lv_area_t *img_coords,
                                          const lv_matrix_t *matrix,
                                          const lv_area_t *clip_area,
                                          const lv_layer_t *layer,
                                          lv_area_t *out_dst_area,
                                          lv_area_t *out_src_area);

static inline void set_mpp_crop(struct mpp_buf *buf, const lv_area_t *area)
{
    buf->crop_en = 1;
    buf->crop.x = area->x1;
    buf->crop.y = area->y1;
    buf->crop.width = lv_area_get_width(area);
    buf->crop.height = lv_area_get_height(area);
}

static inline void set_mask_crop(struct mpp_buf *mask, const struct mpp_buf *src, const lv_point_t *mask_offset)
{
    int32_t offset_x = 0;
    int32_t offset_y = 0;

    if (mask_offset) {
        offset_x = mask_offset->x;
        offset_y = mask_offset->y;
    }

    if(mask) {
        mask->crop_en = 1;
        mask->crop.x = src->crop.x + offset_x;
        mask->crop.y = src->crop.y + offset_y;
        mask->crop.width = src->crop.width;
        mask->crop.height = src->crop.height;
    }
}

static bool calc_blit_crop_no_transform(const lv_area_t *img_coords,
                                        const lv_area_t *clip_area,
                                        const lv_layer_t *layer,
                                        lv_area_t *out_dst_area,
                                        lv_area_t *out_src_area)
{
    lv_area_t clipped_img_area;
    if(!_lv_area_intersect(&clipped_img_area, img_coords, clip_area))
        return false;

    lv_area_copy(out_dst_area, &clipped_img_area);
    lv_area_move(out_dst_area, -layer->buf_area.x1, -layer->buf_area.y1);

    out_src_area->x1 = clipped_img_area.x1 - img_coords->x1;
    out_src_area->y1 = clipped_img_area.y1 - img_coords->y1;
    out_src_area->x2 = clipped_img_area.x2 - img_coords->x1;
    out_src_area->y2 = clipped_img_area.y2 - img_coords->y1;

    return true;
}

static bool calc_blit_crop_with_transform(const lv_area_t *img_coords,
                                          const lv_matrix_t *matrix,
                                          const lv_area_t *clip_area,
                                          const lv_layer_t *layer,
                                          lv_area_t *out_dst_area,
                                          lv_area_t *out_src_area)
{
    int32_t w = lv_area_get_width(img_coords);
    int32_t h = lv_area_get_height(img_coords);

    lv_area_t coords_area = {0, 0, w - 1, h - 1};

    lv_area_t transformed_bbox = lv_matrix_transform_area(matrix, &coords_area);

    lv_area_move(&transformed_bbox, img_coords->x1, img_coords->y1);

    lv_area_t clipped_img_area;
    if(!_lv_area_intersect(&clipped_img_area, &transformed_bbox, clip_area)) {
        return false;
    }

    lv_area_copy(out_dst_area, &clipped_img_area);
    lv_area_move(out_dst_area, -layer->buf_area.x1, -layer->buf_area.y1);

    lv_matrix_t inv_matrix;
    if(!lv_matrix_inverse(&inv_matrix, matrix))
        return false;

    lv_area_t clipped_relative = clipped_img_area;
    lv_area_move(&clipped_relative, -img_coords->x1, -img_coords->y1);

    lv_area_t src_relative = lv_matrix_transform_area(&inv_matrix, &clipped_relative);

    lv_area_t img_bounds = {0, 0, w - 1, h - 1};
    if(!_lv_area_intersect(out_src_area, &src_relative, &img_bounds)) {
        return false;
    }

    return true;
}

void lv_draw_artvg_img(lv_draw_task_t *t, const lv_draw_image_dsc_t *draw_dsc,
                       const lv_area_t *coords)
{
    lv_draw_unit_t *draw_unit = t->draw_unit;
    lv_draw_artvg_unit_t *artvg_unit = (lv_draw_artvg_unit_t *)draw_unit;
    artvg_t *vg = artvg_unit->vg;
    lv_artvg_path_t *lpath = NULL;

    if(!vg) {
        LV_LOG_WARN("artvg device is NULL");
        return;
    }

    if(draw_dsc->header.flags & LV_IMAGE_FLAGS_USER5) {
        unsigned int color = 0;
        int32_t radius = draw_dsc->clip_radius;

        FAKE_IMAGE_PARSE((char *)draw_dsc->src, NULL, NULL, NULL, &color);
        if(radius > 0) {
            float scale = LV_MIN((float)draw_dsc->scale_x / LV_SCALE_NONE,
                                 (float)draw_dsc->scale_y / LV_SCALE_NONE);
            radius = (int32_t)(radius * scale);
        }
        lv_draw_artvg_fake(t, &t->_real_area, radius, color);
        return;
    }

    lv_image_decoder_dsc_t decoder_dsc;
    /* USER1: src is an already-decoded draw buffer (glyph bitmap), no decoder involved */
    bool has_decoded = (draw_dsc->header.flags & LV_IMAGE_FLAGS_USER4);
    if(has_decoded) {
        decoder_dsc.decoded = (const lv_draw_buf_t *)draw_dsc->src;
    } else {
        lv_result_t decode_res = lv_image_decoder_open(&decoder_dsc, draw_dsc->src, NULL);
        if(decode_res != LV_RESULT_OK) {
            LV_LOG_WARN("Failed to decode image");
            return;
        }
    }

    const lv_draw_buf_t *decoded = decoder_dsc.decoded;
    if(!decoded) {
        if(!has_decoded) lv_image_decoder_close(&decoder_dsc);
        return;
    }

    lv_draw_image_sup_t sup;
    sup.alpha_color = draw_dsc->opa < LV_OPA_COVER ? lv_color_white() : lv_color_black();
    sup.palette = NULL;
    sup.palette_size = 0;

    int32_t img_w = draw_dsc->header.w;
    int32_t img_h = draw_dsc->header.h;

    struct mpp_buf *shared_mask = NULL;
    if(draw_dsc->clip_radius > 0) {
        shared_mask = create_radius_mask(vg, draw_dsc,
                                         lv_area_get_width(coords), lv_area_get_height(coords),
                                         coords, &lpath);
    }

    if(!draw_dsc->tile) {
        artvg_img_draw_core_internal(t, draw_dsc, &decoder_dsc, &sup, coords, coords, shared_mask, NULL);
    } else {
        lv_area_t tile_area;
        if(lv_area_get_width(&draw_dsc->image_area) >= 0) {
            tile_area = draw_dsc->image_area;
        } else {
            tile_area = *coords;
        }
        lv_area_set_width(&tile_area, img_w);
        lv_area_set_height(&tile_area, img_h);

        int32_t tile_x_start = tile_area.x1;

        while(tile_area.y1 <= coords->y2) {
            while(tile_area.x1 <= coords->x2) {
                lv_area_t clipped_img_area;
                if(_lv_area_intersect(&clipped_img_area, &tile_area, coords)) {
                    lv_point_t mask_offs;
                    mask_offs.x = tile_area.x1 - coords->x1;
                    mask_offs.y = tile_area.y1 - coords->y1;
                    artvg_img_draw_core_internal(t, draw_dsc, &decoder_dsc, &sup,
                                                  &tile_area,
                                                  &clipped_img_area,
                                                  shared_mask,
                                                  &mask_offs);
                }

                tile_area.x1 += img_w;
                tile_area.x2 += img_w;
            }

            tile_area.y1 += img_h;
            tile_area.y2 += img_h;
            tile_area.x1 = tile_x_start;
            tile_area.x2 = tile_x_start + img_w - 1;
        }
    }

    artvg_flush(vg);

#if !LV_USE_DRAW_ARTVG_SYNC && LV_USE_DRAW_ARTVG_IMAGE_CACHE_ASYNC
    uint32_t batch_id;
    artvg_get_flush_batch(vg, &batch_id);
    if(!has_decoded) {
        lv_image_decoder_dsc_t *decoder_dsc_ptr = (lv_image_decoder_dsc_t *)lv_malloc(sizeof(lv_image_decoder_dsc_t));
        lv_memcpy(decoder_dsc_ptr, &decoder_dsc, sizeof(lv_image_decoder_dsc_t));
        lv_artvg_cache_add(artvg_unit->resource_cache, decoder_dsc_ptr, batch_id, lv_artvg_cache_image_decoder_close_cb, NULL);
    }
    if (shared_mask)
        lv_artvg_cache_add(artvg_unit->resource_cache, shared_mask, batch_id, lv_artvg_mask_image_destory_cb, vg);
    if (lpath)
        lv_artvg_cache_add(artvg_unit->resource_cache, lpath, batch_id, lv_artvg_cache_path_destory_cb, NULL);
#else
    artvg_wait_finish(vg);
    if(!has_decoded) lv_image_decoder_close(&decoder_dsc);
    if (shared_mask)
        artvg_free(vg, shared_mask);
    if (lpath)
        lv_artvg_path_destroy(lpath);
#endif
}

static void artvg_img_draw_core_internal(lv_draw_task_t *t, const lv_draw_image_dsc_t *draw_dsc,
                                         const lv_image_decoder_dsc_t *decoder_dsc, lv_draw_image_sup_t *sup,
                                         const lv_area_t *img_coords, const lv_area_t *clipped_img_area,
                                         struct mpp_buf *shared_mask, const lv_point_t *mask_offset)
{
    LV_UNUSED(sup);

    lv_draw_unit_t *draw_unit = t->draw_unit;
    lv_draw_artvg_unit_t *artvg_unit = (lv_draw_artvg_unit_t *)draw_unit;
    artvg_t *vg = artvg_unit->vg;
    if(!vg) {
        LV_LOG_WARN("artvg device is NULL");
        return;
    }

    lv_layer_t *layer = t->target_layer;
    lv_draw_buf_t *draw_buf = layer->draw_buf;
    const lv_draw_buf_t *decoded = decoder_dsc->decoded;

    struct mpp_buf src = {0};
    struct mpp_buf dst = {0};

    /* Initialize destination buffer (always from display buffer) */
    if(lv_artvg_mpp_buf_init(&dst, draw_buf) != 0) {
        LV_LOG_WARN("artvg task rejected: buffer is not DMA-BUF");
        return;
    }

    /* Initialize source buffer (handles MPP and regular buffers) */
    if(lv_artvg_mpp_buf_init(&src, decoded) != 0) {
        LV_LOG_WARN("artvg task rejected: buffer is not DMA-BUF");
        return;
    }

    artvg_ctrl_t ctrl = {0};
    configure_alpha_blend(&ctrl, draw_dsc, decoded);
    configure_recolor(&ctrl, draw_dsc);
    configure_colorkey(&ctrl, draw_dsc);

    if(use_blit_path(draw_dsc)) {
        draw_with_blit(vg, &src, &dst, &ctrl, draw_dsc, img_coords, layer, t, shared_mask, mask_offset);
    } else {
        draw_with_affine(vg, artvg_unit, &src, &dst, &ctrl, draw_dsc, img_coords, layer, t, shared_mask, mask_offset);
    }

    lv_artvg_mpp_buf_deinit(&src);
    lv_artvg_mpp_buf_deinit(&dst);
}

static void configure_alpha_blend(artvg_ctrl_t *ctrl, const lv_draw_image_dsc_t *draw_dsc,
                                  const lv_draw_buf_t *decoded)
{
    bool has_alpha_channel = false;

    switch(decoded->header.cf) {
        case LV_COLOR_FORMAT_XRGB8888:
            /* XRGB: alpha byte is padding, no per-pixel alpha; global alpha only */
            ctrl->alpha_en = 1;
            ctrl->alpha_rules = ARTVG_BLEND_SRC_OVER;
            ctrl->pixel_op = lv_blend_mode_to_artvg_blend(draw_dsc->blend_mode);
            ctrl->src_global_alpha = draw_dsc->opa;
            ctrl->src_alpha_mode = ARTVG_ALPHA_GLOBAL;
            ctrl->dst_alpha_mode = ARTVG_ALPHA_GLOBAL;
            ctrl->dst_global_alpha = 0xFF;
            return;
        case LV_COLOR_FORMAT_ARGB8888_PREMULTIPLIED:
            has_alpha_channel = true;
            break;
        case LV_COLOR_FORMAT_ARGB8888:
        case LV_COLOR_FORMAT_ARGB1555:
        case LV_COLOR_FORMAT_ARGB4444:
        case LV_COLOR_FORMAT_A8:
        case LV_COLOR_FORMAT_A4:
            has_alpha_channel = true;
            break;
        default:
            has_alpha_channel = false;
            break;
    }

    if(has_alpha_channel) {
        ctrl->alpha_en = 1;
        ctrl->alpha_rules = ARTVG_BLEND_SRC_OVER;
        ctrl->pixel_op = lv_blend_mode_to_artvg_blend(draw_dsc->blend_mode);
        ctrl->src_global_alpha = draw_dsc->opa;
        ctrl->src_alpha_mode = ARTVG_ALPHA_MIXED;
    }
}

static void configure_recolor(artvg_ctrl_t *ctrl, const lv_draw_image_dsc_t *draw_dsc)
{
    if(draw_dsc->recolor_opa >= LV_OPA_MIN) {
        ctrl->src_recolor_en = 1;
        ctrl->src_recolor_value = lv_color_to_argb8888(draw_dsc->recolor, draw_dsc->recolor_opa);
    }
}

static void configure_colorkey(artvg_ctrl_t *ctrl, const lv_draw_image_dsc_t *draw_dsc)
{
    if(draw_dsc->colorkey) {
        ctrl->color_key_en = 1;
        ctrl->color_key_value = lv_color_to_argb8888(draw_dsc->colorkey->low, LV_OPA_COVER);
    }
}

static bool use_blit_path(const lv_draw_image_dsc_t *dsc)
{
    bool no_scale = (dsc->scale_x == LV_SCALE_NONE && dsc->scale_y == LV_SCALE_NONE);
    bool no_skew = (dsc->skew_x == 0 && dsc->skew_y == 0);

    bool is_90_multiple = (dsc->rotation == 0) ||
                          (dsc->rotation == 900) ||
                          (dsc->rotation == 1800) ||
                          (dsc->rotation == 2700);

    return no_scale && no_skew && is_90_multiple;
}

static void build_blit_ctl(artvg_blit_ctl_t *ctl, const lv_draw_image_dsc_t *dsc)
{
    switch(dsc->rotation) {
        case 0:
            ctl->rotate = ARTVG_ROTATE_0;
            break;
        case 900:
            ctl->rotate = ARTVG_ROTATE_90;
            break;
        case 1800:
            ctl->rotate = ARTVG_ROTATE_180;
            break;
        case 2700:
            ctl->rotate = ARTVG_ROTATE_270;
            break;
        default:
            ctl->rotate = ARTVG_ROTATE_0;
            break;
    }

    ctl->mirror = ARTVG_MIRROR_NONE;
}

static struct mpp_buf *create_radius_mask(artvg_t *vg, const lv_draw_image_dsc_t *dsc,
                                          int32_t buf_w, int32_t buf_h,
                                          const lv_area_t *task_coords,
                                          lv_artvg_path_t **lpath_ptr)
{
    if(dsc->clip_radius <= 0) return NULL;

    struct mpp_buf *radius_mask = artvg_allocate(vg, buf_w, buf_h, MPP_FMT_A8);
    if(!radius_mask) {
        LV_LOG_WARN("Failed to allocate radius mask buffer");
        return NULL;
    }

    lv_artvg_path_t *path = lv_artvg_path_create(vg);
    if(!path) {
        LV_LOG_WARN("Failed to create path for radius mask");
        artvg_free(vg, radius_mask);
        return NULL;
    }

    float rx = (float)(dsc->image_area.x1 - task_coords->x1);
    float ry = (float)(dsc->image_area.y1 - task_coords->y1);
    float rw = (float)lv_area_get_width(&dsc->image_area);
    float rh = (float)lv_area_get_height(&dsc->image_area);

    lv_artvg_path_append_rect(path, rx, ry, rw, rh, (float)dsc->clip_radius);
    lv_artvg_path_finish(path);

    artvg_gradient_t gradient = {
        .count = 1,
        .colors[0] = 0xFFFFFFFF,
        .stops[0] = 0.0f,
    };

    artvg_vector_ctl_t vctl = {
        .fill_rule = ARTVG_FILL_NON_ZERO,
        .curve_flat_limit = 10,
    };

    artvg_error_t err = artvg_draw_path(vg, radius_mask, path->path, NULL,
                                        NULL, &gradient, &vctl);
    if(err != ARTVG_SUCCESS) {
        LV_LOG_WARN("artvg_draw_path for radius mask failed: %d", err);
        lv_artvg_path_destroy(path);
        artvg_free(vg, radius_mask);
        return NULL;
    }

    artvg_flush(vg);

    *lpath_ptr = path;
    return radius_mask;
}

static void draw_with_blit(artvg_t *vg, struct mpp_buf *src, struct mpp_buf *dst,
                           artvg_ctrl_t *ctrl,
                           const lv_draw_image_dsc_t *dsc,
                           const lv_area_t *img_coords,
                           lv_layer_t *layer, lv_draw_task_t *t,
                           struct mpp_buf *shared_mask, const lv_point_t *mask_offset)
{
    lv_area_t dst_area, src_area;

    if(dsc->rotation == 0) {
        if(!calc_blit_crop_no_transform(img_coords, &t->clip_area, layer, &dst_area, &src_area))
            return;
    } else {
        lv_matrix_t lv_matrix;
        lv_matrix_identity(&lv_matrix);
        lv_matrix_translate(&lv_matrix, dsc->pivot.x, dsc->pivot.y);
        lv_matrix_rotate(&lv_matrix, (float)dsc->rotation / 10.0f);
        lv_matrix_translate(&lv_matrix, (float)-dsc->pivot.x, (float)-dsc->pivot.y);

        if(!calc_blit_crop_with_transform(img_coords, &lv_matrix, &t->clip_area, layer, &dst_area, &src_area))
            return;
    }

    set_mpp_crop(src, &src_area);
    set_mpp_crop(dst, &dst_area);
    set_mask_crop(shared_mask, src, mask_offset);

    artvg_blit_ctl_t blit_ctl = {0};
    build_blit_ctl(&blit_ctl, dsc);

    artvg_error_t err = artvg_blit(vg, src, dst, shared_mask, ctrl, &blit_ctl);
    if(err != ARTVG_SUCCESS) {
        LV_LOG_WARN("artvg_blit failed: %d", err);
    }
}

static void lv_artvg_build_affine_matrix(artvg_matrix_t *out_matrix,
                                         const lv_matrix_t *M_screen,
                                         const lv_area_t *src_area,
                                         const lv_area_t *dst_area)
{
    float src_x = (float)src_area->x1;
    float src_y = (float)src_area->y1;
    float dst_x = (float)dst_area->x1;
    float dst_y = (float)dst_area->y1;

    lv_matrix_t T_inv;
    lv_matrix_identity(&T_inv);
    lv_matrix_translate(&T_inv, -dst_x, -dst_y);

    lv_matrix_t T_src;
    lv_matrix_identity(&T_src);
    lv_matrix_translate(&T_src, src_x, src_y);

    lv_matrix_t M_final;
    lv_matrix_identity(&M_final);
    lv_matrix_multiply(&M_final, &T_inv);
    lv_matrix_multiply(&M_final, M_screen);
    lv_matrix_multiply(&M_final, &T_src);

    for(int i = 0; i < 3; i++) {
        for(int j = 0; j < 3; j++) {
            out_matrix->m[i][j] = M_final.m[i][j];
        }
    }
}

static void draw_with_affine(artvg_t *vg, lv_draw_artvg_unit_t *unit,
                             struct mpp_buf *src, struct mpp_buf *dst,
                             artvg_ctrl_t *ctrl,
                             const lv_draw_image_dsc_t *dsc,
                             const lv_area_t *img_coords,
                             lv_layer_t *layer, lv_draw_task_t *t,
                             struct mpp_buf *shared_mask, const lv_point_t *mask_offset)
{
    LV_UNUSED(unit);

    lv_matrix_t M_local;
    build_lv_matrix(&M_local, dsc);

    lv_matrix_t M_screen;
    lv_matrix_identity(&M_screen);
    lv_matrix_translate(&M_screen, (float)img_coords->x1, (float)img_coords->y1);
    lv_matrix_multiply(&M_screen, &M_local);

    lv_area_t dst_area, src_area;
    if(!calc_blit_crop_with_transform(img_coords, &M_local, &t->clip_area, layer, &dst_area, &src_area))
        return;

    artvg_matrix_t artvg_matrix;
    lv_artvg_build_affine_matrix(&artvg_matrix, &M_screen, &src_area, &dst_area);

    set_mpp_crop(src, &src_area);
    set_mpp_crop(dst, &dst_area);
    set_mask_crop(shared_mask, src, mask_offset);

    artvg_transform_edge_t edge = {
        .fill_en = 0,
        .blend_en = 0,
        .pad_mode = ARTVG_PAD_MODE_FIXED_COLOR,
        .fill_color = 0x00000000,
    };
    artvg_error_t err = artvg_affine(vg, src, dst, shared_mask,
                                     &artvg_matrix, ctrl, &edge);
    if (err != ARTVG_SUCCESS) {
        LV_LOG_WARN("artvg_affine failed: %d", err);
    }
}

static void build_lv_matrix(lv_matrix_t *matrix, const lv_draw_image_dsc_t *dsc)
{
    lv_matrix_identity(matrix);

    lv_matrix_translate(matrix, dsc->pivot.x, dsc->pivot.y);
    if(dsc->rotation != 0) {
        lv_matrix_rotate(matrix, dsc->rotation * 0.1f);
    }

    if(dsc->scale_x != LV_SCALE_NONE || dsc->scale_y != LV_SCALE_NONE) {
        lv_matrix_scale(
            matrix,
            (float)dsc->scale_x / LV_SCALE_NONE,
            (float)dsc->scale_y / LV_SCALE_NONE
        );
    }

    if(dsc->skew_x != 0 || dsc->skew_y != 0) {
        lv_matrix_skew(matrix, dsc->skew_x, dsc->skew_y);
    }

    lv_matrix_translate(matrix, -dsc->pivot.x, -dsc->pivot.y);
}

#endif /* LV_USE_DRAW_ARTVG_IMAGE */
#endif /* LV_USE_DRAW_ARTVG */
