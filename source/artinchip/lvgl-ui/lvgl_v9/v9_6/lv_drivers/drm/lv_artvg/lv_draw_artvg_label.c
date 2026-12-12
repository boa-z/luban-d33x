/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  ZeQuan Liang <zequan.liang@artinchip.com>
 */

#include "lv_draw_artvg.h"
#if LV_USE_FREETYPE
#include "src/font/freetype/lv_freetype_private.h"
#endif
#include "src/draw/lv_draw_label_private.h"
#include "src/draw/sw/blend/lv_draw_sw_blend_private.h"
#include "src/draw/sw/lv_draw_sw_mask.h"
#include "src/draw/lv_draw_image_private.h"
#include "src/misc/cache/lv_cache_entry_private.h"
#include "src/misc/cache/lv_cache.h"
#include "src/draw/sw/lv_draw_sw.h"

#if LV_USE_DRAW_ARTVG
#if LV_USE_DRAW_ARTVG_LABEL

static void draw_letter_cb(lv_draw_task_t * t, lv_draw_glyph_dsc_t * glyph_draw_dsc,
                           lv_draw_fill_dsc_t * fill_draw_dsc, const lv_area_t * fill_area);

#if LV_USE_FREETYPE
static void artvg_outline_event_cb(lv_event_t * e);
static void artvg_outline_push(lv_draw_artvg_unit_t * u, const lv_freetype_outline_event_param_t * param);
static void artvg_draw_letter_outline(lv_draw_task_t * t, const lv_draw_glyph_dsc_t * dsc);
#endif
static void artvg_draw_letter_bitmap(lv_draw_task_t *t, const lv_draw_glyph_dsc_t *dsc);

void lv_draw_artvg_label_init(lv_draw_artvg_unit_t * u)
{
    LV_ASSERT_NULL(u);

#if LV_USE_FREETYPE
    lv_freetype_outline_add_event(artvg_outline_event_cb, LV_EVENT_ALL, u);
#endif
}

void lv_draw_artvg_label(lv_draw_task_t * t, const lv_draw_label_dsc_t * dsc,
                         const lv_area_t * coords)
{
    lv_draw_label_iterate_characters(t, dsc, coords, draw_letter_cb);
}

void lv_draw_artvg_letter(lv_draw_task_t * t, const lv_draw_letter_dsc_t * dsc,
                          const lv_area_t * coords)
{
    if(dsc->opa <= LV_OPA_MIN)
        return;

    lv_draw_glyph_dsc_t glyph_dsc;
    lv_draw_glyph_dsc_init(&glyph_dsc);
    glyph_dsc.opa = dsc->opa;
    glyph_dsc.bg_coords = NULL;
    glyph_dsc.color = dsc->color;
    glyph_dsc.rotation = dsc->rotation;
    glyph_dsc.pivot = dsc->pivot;

    lv_draw_unit_draw_letter(t, &glyph_dsc, &(lv_point_t) {
        .x = coords->x1, .y = coords->y1
    },
    dsc->font, dsc->unicode, draw_letter_cb);

    if(glyph_dsc._draw_buf) {
        lv_draw_buf_destroy(glyph_dsc._draw_buf);
        glyph_dsc._draw_buf = NULL;
    }
}

static void draw_letter_cb(lv_draw_task_t * t, lv_draw_glyph_dsc_t * glyph_draw_dsc,
                           lv_draw_fill_dsc_t * fill_draw_dsc, const lv_area_t * fill_area)
{
    lv_draw_artvg_unit_t * u = (lv_draw_artvg_unit_t *)t->draw_unit;
#if LV_USE_DRAW_ARTVG_BITMAP_FONT_CACHE
    lv_cache_entry_t * cache_entry = NULL;
#endif

    if(glyph_draw_dsc) {
        switch(glyph_draw_dsc->format) {
            case LV_FONT_GLYPH_FORMAT_NONE: {
#if LV_USE_FONT_PLACEHOLDER
                    if(glyph_draw_dsc->bg_coords == NULL) break;
                    /* Draw a placeholder rectangle*/
                    lv_draw_border_dsc_t border_draw_dsc;
                    lv_draw_border_dsc_init(&border_draw_dsc);
                    border_draw_dsc.opa = glyph_draw_dsc->opa;
                    border_draw_dsc.color = glyph_draw_dsc->color;
                    border_draw_dsc.width = 1;
#if LV_USE_DRAW_ARTVG_BORDER
                    lv_draw_artvg_border(t, &border_draw_dsc, glyph_draw_dsc->bg_coords);
#else
                    lv_draw_sw_border(t, &border_draw_dsc, glyph_draw_dsc->bg_coords);
#if LV_USE_DRAW_ARTVG_PARTIAL_FLUSH
                    lv_artvg_flush_task_area(t);
#endif
#endif
#endif
                }
                break;
            /* A1-A8: all bitmap glyph formats */
            case LV_FONT_GLYPH_FORMAT_A1:
            case LV_FONT_GLYPH_FORMAT_A2:
            case LV_FONT_GLYPH_FORMAT_A3:
            case LV_FONT_GLYPH_FORMAT_A4:
            case LV_FONT_GLYPH_FORMAT_A8:
             {
                    const lv_font_t * resolved_font = glyph_draw_dsc->g->resolved_font;
                    /* Path 1: Built-in A8 font → raw bitmap SW blend */
                    if(lv_font_has_static_bitmap(resolved_font) && glyph_draw_dsc->g->format == LV_FONT_GLYPH_FORMAT_A8) {
                            lv_area_t mask_area = *glyph_draw_dsc->letter_coords;
                            glyph_draw_dsc->g->req_raw_bitmap = 1;
                            const void * bitmap = lv_font_get_glyph_static_bitmap(glyph_draw_dsc->g);
                            lv_draw_sw_blend_dsc_t blend_dsc;
                            lv_memzero(&blend_dsc, sizeof(blend_dsc));
                            blend_dsc.color = glyph_draw_dsc->color;
                            blend_dsc.opa = glyph_draw_dsc->opa;
                            blend_dsc.mask_buf = bitmap;
                            blend_dsc.mask_area = &mask_area;
                            blend_dsc.mask_stride = glyph_draw_dsc->g->stride;
                            blend_dsc.blend_area = glyph_draw_dsc->letter_coords;
                            blend_dsc.mask_res = LV_DRAW_SW_MASK_RES_CHANGED;
                            artvg_wait_finish(u->vg);
#if !LV_USE_DRAW_ARTVG_SYNC
                            lv_artvg_cache_cleanup(u->resource_cache);
#endif
                            lv_draw_sw_blend(t, &blend_dsc);
#if LV_USE_DRAW_ARTVG_PARTIAL_FLUSH
                            lv_artvg_flush_task_area(t);
#endif
                    } else {
                        /* A1-A4 static / dynamic → expand to A8 then render */
                        if(resolved_font->release_glyph) {
                            /* Path 2: Freetype etc. with own cache → direct get */
                            glyph_draw_dsc->glyph_data = lv_font_get_glyph_bitmap(glyph_draw_dsc->g, glyph_draw_dsc->_draw_buf);
                        } else {
#if LV_USE_DRAW_ARTVG_BITMAP_FONT_CACHE
                            /* Path 3: Built-in A1-A4 font → expand to A8 then cache */
                            glyph_draw_dsc->glyph_data = lv_artvg_bitmap_font_cache_get(u, glyph_draw_dsc->g, &cache_entry);
#else
                            glyph_draw_dsc->glyph_data = lv_font_get_glyph_bitmap(glyph_draw_dsc->g, glyph_draw_dsc->_draw_buf);
#endif
                        }

                        lv_draw_buf_t *glyph_buf = (lv_draw_buf_t *)glyph_draw_dsc->glyph_data;
                        if(!glyph_buf) {
                            break;
                        }
                        if(!lv_artvg_draw_buf_supported(glyph_buf)) {
                            lv_area_t mask_area = *glyph_draw_dsc->letter_coords;
                            lv_draw_sw_blend_dsc_t blend_dsc;
                            lv_memzero(&blend_dsc, sizeof(blend_dsc));
                            blend_dsc.color = glyph_draw_dsc->color;
                            blend_dsc.opa = glyph_draw_dsc->opa;
                            blend_dsc.mask_buf = glyph_buf->data;
                            blend_dsc.mask_area = &mask_area;
                            blend_dsc.mask_stride = glyph_buf->header.stride;
                            blend_dsc.blend_area = glyph_draw_dsc->letter_coords;
                            blend_dsc.mask_res = LV_DRAW_SW_MASK_RES_CHANGED;
                            artvg_wait_finish(u->vg);
#if !LV_USE_DRAW_ARTVG_SYNC
                            lv_artvg_cache_cleanup(u->resource_cache);
#endif
                            lv_draw_sw_blend(t, &blend_dsc);
#if LV_USE_DRAW_ARTVG_PARTIAL_FLUSH
                            lv_artvg_flush_task_area(t);
#endif
                        } else {
                            artvg_draw_letter_bitmap(t, glyph_draw_dsc);
                        }
                    }
                }
                break;
            case LV_FONT_GLYPH_FORMAT_IMAGE: {
                    glyph_draw_dsc->glyph_data = lv_font_get_glyph_bitmap(glyph_draw_dsc->g, glyph_draw_dsc->_draw_buf);
                    if(!glyph_draw_dsc->glyph_data) {
                        return;
                    }

                    lv_draw_image_dsc_t image_dsc;
                    lv_draw_image_dsc_init(&image_dsc);
                    image_dsc.opa = glyph_draw_dsc->opa;
                    image_dsc.src = glyph_draw_dsc->glyph_data;
                    image_dsc.header.flags |= LV_IMAGE_FLAGS_USER4; /* already decoded */
                    image_dsc.rotation = glyph_draw_dsc->rotation;

                    lv_draw_buf_t *img_buf = (lv_draw_buf_t *)glyph_draw_dsc->glyph_data;
                    if(!lv_artvg_draw_buf_supported(img_buf)) {
                        lv_draw_sw_image(t, &image_dsc, glyph_draw_dsc->letter_coords);
#if LV_USE_DRAW_ARTVG_PARTIAL_FLUSH
                        lv_artvg_flush_task_area(t);
#endif
                    } else {
                        lv_draw_artvg_img(t, &image_dsc, glyph_draw_dsc->letter_coords);
                    }
                }
                break;
#if LV_USE_FREETYPE
            case LV_FONT_GLYPH_FORMAT_VECTOR: {
                    if(lv_freetype_is_outline_font(glyph_draw_dsc->g->resolved_font)) {
                        if(!glyph_draw_dsc->glyph_data) {
                            return;
                        }
                        artvg_draw_letter_outline(t, glyph_draw_dsc);
                    }
                }
                break;
#endif
            default:
                break;
        }
    }

    if(fill_draw_dsc && fill_area) {
        lv_draw_artvg_fill(t, fill_draw_dsc, fill_area);
    }

    if(glyph_draw_dsc) {
#if !LV_USE_DRAW_ARTVG_SYNC
        uint32_t batch_id;
        artvg_get_flush_batch(u->vg, &batch_id);

#if LV_USE_DRAW_ARTVG_BITMAP_FONT_CACHE
        if(cache_entry) {
            /* Defer release of ArtVG bitmap font cache entry (Path 3: built-in A1-A4) */
            lv_artvg_cache_add(u->resource_cache, cache_entry, batch_id,
                               lv_artvg_font_cache_release_cb, u->bitmap_font_cache);
        }
#endif

        if(glyph_draw_dsc->g->entry) {
            /* Hold LVGL font cache entry until GPU batch completes (Path 2: Freetype bitmap, VECTOR).
             * lv_draw_unit_draw_letter calls lv_font_glyph_release_draw_data after cb,
             * which would release this entry while GPU still reads from it asynchronously. */
            lv_cache_entry_acquire_data(glyph_draw_dsc->g->entry);
            lv_artvg_cache_add(u->resource_cache, glyph_draw_dsc->g->entry, batch_id,
                               lv_artvg_font_cache_release_cb,
                               (void *)((lv_cache_entry_t *)glyph_draw_dsc->g->entry)->cache);
        } else if(glyph_draw_dsc->glyph_data) {
#if !LV_USE_DRAW_ARTVG_BITMAP_FONT_CACHE
            /* No bitmap font cache: glyph_data is the caller-owned temporary buffer destroyed
             * after this callback, so the GPU must finish reading it before we return. */
            artvg_wait_finish(u->vg);
#endif
        }
#else
#if LV_USE_DRAW_ARTVG_BITMAP_FONT_CACHE
        if(cache_entry || glyph_draw_dsc->g->entry) {
            artvg_wait_finish(u->vg);
        }
        if(cache_entry) {
            lv_cache_release(u->bitmap_font_cache, cache_entry, NULL);
        }
#else
        if(glyph_draw_dsc->g->entry || glyph_draw_dsc->glyph_data) {
            artvg_wait_finish(u->vg);
        }
#endif
#endif
    }
}

#if LV_USE_FREETYPE

static void artvg_outline_push(lv_draw_artvg_unit_t * u, const lv_freetype_outline_event_param_t * param)
{
    artvg_path_t * path = (artvg_path_t *)param->outline;
    artvg_t * vg = u->vg;

    /*
     * 1: Reverse the Y-axis coordinate direction to achieve the conversion from the Cartesian coordinate system to the LCD coordinate system.
     * 2: Convert the fixed-point format to float format in advance (divide by 64) to avoid subsequent continued division by 64, which would cause hardware overflow.
    */
    switch(param->type) {
        case LV_FREETYPE_OUTLINE_END:
            artvg_path_finish(vg, path);
            break;
        case LV_FREETYPE_OUTLINE_MOVE_TO:
            artvg_path_move_to(vg, path,
                               LV_FREETYPE_F26DOT6_TO_FLOAT(param->to.x),
                               -LV_FREETYPE_F26DOT6_TO_FLOAT(param->to.y));
            break;
        case LV_FREETYPE_OUTLINE_LINE_TO:
            artvg_path_line_to(vg, path,
                               LV_FREETYPE_F26DOT6_TO_FLOAT(param->to.x),
                               -LV_FREETYPE_F26DOT6_TO_FLOAT(param->to.y));
            break;
        case LV_FREETYPE_OUTLINE_CUBIC_TO:
            artvg_path_cubic_to(vg, path,
                                LV_FREETYPE_F26DOT6_TO_FLOAT(param->control1.x),
                                -LV_FREETYPE_F26DOT6_TO_FLOAT(param->control1.y),
                                LV_FREETYPE_F26DOT6_TO_FLOAT(param->control2.x),
                                -LV_FREETYPE_F26DOT6_TO_FLOAT(param->control2.y),
                                LV_FREETYPE_F26DOT6_TO_FLOAT(param->to.x),
                                -LV_FREETYPE_F26DOT6_TO_FLOAT(param->to.y));
            break;
        case LV_FREETYPE_OUTLINE_CONIC_TO:
            artvg_path_quad_to(vg, path,
                               LV_FREETYPE_F26DOT6_TO_FLOAT(param->control1.x),
                               -LV_FREETYPE_F26DOT6_TO_FLOAT(param->control1.y),
                               LV_FREETYPE_F26DOT6_TO_FLOAT(param->to.x),
                               -LV_FREETYPE_F26DOT6_TO_FLOAT(param->to.y));
            break;
        case LV_FREETYPE_OUTLINE_BORDER_START:
            /* Stroke font separator, not supported by ArtVG yet */
            break;
        default:
            LV_LOG_ERROR("unknown outline type: %d", param->type);
            break;
    }
}

static void artvg_outline_event_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_freetype_outline_event_param_t * param = lv_event_get_param(e);
    lv_draw_artvg_unit_t * u = (lv_draw_artvg_unit_t *)s_artvg_unit;

    switch(code) {
        case LV_EVENT_CREATE:
            param->outline = artvg_path_allocate(u->vg);
            break;
        case LV_EVENT_DELETE:
            artvg_path_free(u->vg, (artvg_path_t *)param->outline);
            break;
        case LV_EVENT_INSERT:
            artvg_outline_push(u, param);
            break;
        default:
            LV_LOG_WARN("unknown event code: %d", code);
            break;
    }
}

#endif /* LV_USE_FREETYPE */

static void artvg_draw_letter_bitmap(lv_draw_task_t * t, const lv_draw_glyph_dsc_t * dsc)
{
    lv_draw_image_dsc_t img_dsc;
    lv_draw_image_dsc_init(&img_dsc);
    img_dsc.src = dsc->glyph_data;
    img_dsc.header.flags |= LV_IMAGE_FLAGS_USER4; /* already decoded */
    img_dsc.opa = dsc->opa;
    img_dsc.rotation = dsc->rotation;
    img_dsc.pivot = dsc->pivot;
    img_dsc.scale_x = LV_SCALE_NONE;
    img_dsc.scale_y = LV_SCALE_NONE;
    img_dsc.blend_mode = LV_BLEND_MODE_NORMAL;
    img_dsc.recolor = dsc->color;
    img_dsc.recolor_opa = LV_OPA_100;

    lv_draw_artvg_img(t, &img_dsc, dsc->letter_coords);
}

#if LV_USE_FREETYPE

static bool draw_letter_clip_areas(lv_draw_task_t * t, const lv_draw_glyph_dsc_t * dsc,
                                   lv_area_t * draw_area)
{
    *draw_area = *dsc->letter_coords;

    if(dsc->rotation) {
        const lv_point_t pivot = {
            .x = dsc->pivot.x,
            .y = dsc->g->box_h + dsc->g->ofs_y
        };

        lv_image_buf_get_transformed_area(
            draw_area,
            lv_area_get_width(dsc->letter_coords),
            lv_area_get_height(dsc->letter_coords),
            dsc->rotation,
            LV_SCALE_NONE,
            LV_SCALE_NONE,
            &pivot);
        lv_area_move(draw_area, dsc->letter_coords->x1, dsc->letter_coords->y1);
    }

    if(!_lv_area_intersect(draw_area, &t->clip_area, draw_area)) {
        return false;
    }

    /* Guard against F26DOT6 to integer truncation at edges */
    draw_area->x1 -= 1;
    draw_area->y1 -= 1;
    draw_area->x2 += 1;
    draw_area->y2 += 1;

    /* The guarded rect must stay inside the clip area (i.e. the buffer) */
    if(!_lv_area_intersect(draw_area, &t->clip_area, draw_area)) {
        return false;
    }

    return true;
}

static void artvg_draw_letter_outline(lv_draw_task_t * t, const lv_draw_glyph_dsc_t * dsc)
{
    LV_PROFILER_DRAW_BEGIN;
    lv_draw_artvg_unit_t * u = (lv_draw_artvg_unit_t *)t->draw_unit;
    artvg_t * vg = u->vg;
    if(!vg) {
        LV_PROFILER_DRAW_END;
        return;
    }

    artvg_path_t * path = (artvg_path_t *)dsc->glyph_data;
    if(!path) {
        LV_PROFILER_DRAW_END;
        return;
    }

    lv_layer_t * layer = t->target_layer;
    lv_draw_buf_t * draw_buf = layer->draw_buf;

    uint32_t scale_f26 = lv_freetype_outline_get_scale(dsc->g->resolved_font);
    float scale = LV_FREETYPE_F26DOT6_TO_FLOAT(scale_f26);

    /* Glyph origin (baseline) in screen coordinates.
     * Baseline = letter_coords.y1 + box_h + ofs_y
     *           = pos->y + (line_height - base_line) */
    lv_point_t glyph_pos = {
        .x = dsc->letter_coords->x1 - dsc->g->ofs_x,
        .y = dsc->letter_coords->y1 + dsc->g->box_h + dsc->g->ofs_y
    };

    lv_area_t draw_area;
    if(!draw_letter_clip_areas(t, dsc, &draw_area)) {
        LV_PROFILER_DRAW_END;
        return;
    }

    artvg_matrix_t matrix;
    artvg_matrix_identity(&matrix);
    artvg_matrix_translate((float)glyph_pos.x, (float)glyph_pos.y, &matrix);
    if(dsc->rotation) {
        float pivot_x = (float)dsc->pivot.x;
        float pivot_y = (float)(dsc->g->box_h + dsc->g->ofs_y);
        artvg_matrix_translate(pivot_x, pivot_y, &matrix);
        artvg_matrix_rotate((float)dsc->rotation / 10.0f, &matrix);
        artvg_matrix_translate(-pivot_x, -pivot_y, &matrix);
    }
    artvg_matrix_translate(-(float)draw_area.x1, -(float)draw_area.y1, &matrix);
    artvg_matrix_scale(scale, scale, &matrix);

    if(!lv_artvg_draw_buf_supported(draw_buf)) {
        LV_PROFILER_DRAW_END;
        return;
    }

    struct mpp_buf dst = {0};
    if(lv_artvg_mpp_buf_init_layer(&dst, draw_buf, &draw_area, &layer->buf_area) != 0) {
        LV_LOG_WARN("artvg task rejected: buffer is not DMA-BUF");
        return;
    }

    /* Vector draw: HW generates A8 mask only. Color alpha is ignored.  All opacity controlled by src_global_alpha. */
    artvg_ctrl_t ctrl = {
        .alpha_en = 1,
        .src_global_alpha = dsc->opa,
        .alpha_rules = ARTVG_BLEND_SRC_OVER,
        .src_alpha_mode = ARTVG_ALPHA_MIXED,
    };

    artvg_gradient_t gradient = {
        .count = 1,
        .colors[0] = lv_color_to_argb8888(dsc->color, LV_OPA_COVER),
        .stops[0] = 0.0f
    };

    artvg_vector_ctl_t vctl = {
        .fill_rule = ARTVG_FILL_NON_ZERO,
        .curve_flat_limit = 10
    };

    artvg_error_t err = artvg_draw_path(vg, &dst, path, &matrix, &ctrl, &gradient, &vctl);
    if(err != ARTVG_SUCCESS) {
        LV_LOG_ERROR("artvg_draw_path failed: %d", err);
    }

    artvg_flush(vg);
#if LV_USE_DRAW_ARTVG_SYNC
    artvg_wait_finish(vg);
#endif

    lv_artvg_mpp_buf_deinit(&dst);

    LV_PROFILER_DRAW_END;
}
#endif /* LV_USE_FREETYPE */
#endif /* LV_USE_DRAW_ARTVG_LABEL */
#endif /* LV_USE_DRAW_ARTVG */
