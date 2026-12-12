/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  ZeQuan Liang <zequan.liang@artinchip.com>
 */

#include "lv_draw_artvg.h"
#include "../lv_disp_types.h"

#if LV_USE_DRAW_ARTVG

#if LV_USE_DRAW_ARTVG_BUF_HANDLER
#include "lv_draw_buf_artvg.h"
#endif

#if !LV_USE_DRAW_ARTVG_SYNC
#include "lv_artvg_cache.h"
#endif

#include "lv_artvg_path.h"

static bool lv_fmt_is_mpp_buf(uint32_t flags)
{
    if(flags & LV_IMAGE_FLAGS_USER8)
        return true;
    else
        return false;
}

static const drm_buffer_t *find_disp_buf(const aic_disp_t *aic_disp,
                                         const drm_dev_t *drm_dev,
                                         const uint8_t *data)
{
    int i;

    if (aic_disp->draw_buf && aic_disp->draw_buf->map == data)
        return aic_disp->draw_buf;

    if (aic_disp->draw_buf2 && aic_disp->draw_buf2->map == data)
        return aic_disp->draw_buf2;

    for (i = 0; i < 2; i++) {
        if (drm_dev->drm_bufs[i].map == data)
            return &drm_dev->drm_bufs[i];
    }

    return NULL;
}

int lv_artvg_drm_disp_buf_check(const uint8_t *data)
{
    lv_display_t *disp = lv_display_get_default();
    aic_disp_t *aic_disp = lv_display_get_user_data(disp);
    drm_dev_t * drm_dev = lv_display_get_driver_data(disp);

    return find_disp_buf(aic_disp, drm_dev, data) ? 0 : -1;
}

int lv_artvg_drm_disp_buf_fd(const uint8_t *data)
{
    lv_display_t *disp = lv_display_get_default();
    aic_disp_t *aic_disp = lv_display_get_user_data(disp);
    drm_dev_t * drm_dev = lv_display_get_driver_data(disp);
    const drm_buffer_t *buf = find_disp_buf(aic_disp, drm_dev, data);

    return buf ? buf->fd : 0;
}

unsigned int lv_artvg_drm_disp_buf_phy_addr(const uint8_t *data)
{
    lv_display_t *disp = lv_display_get_default();
    aic_disp_t *aic_disp = lv_display_get_user_data(disp);
    drm_dev_t * drm_dev = lv_display_get_driver_data(disp);
    const drm_buffer_t *buf = find_disp_buf(aic_disp, drm_dev, data);

    return buf ? buf->phy_addr : 0;
}

enum mpp_buf_type lv_artvg_drm_disp_buf_type(void)
{
    return MPP_PHY_ADDR;
}

bool artvg_dst_fmt_supported(lv_color_format_t cf)
{
    switch(cf) {
        /* RGB formats */
        case LV_COLOR_FORMAT_RGB565:
        case LV_COLOR_FORMAT_RGB565_SWAPPED:
        case LV_COLOR_FORMAT_RGB888:
        /* ARGB formats */
        case LV_COLOR_FORMAT_ARGB8888:
        case LV_COLOR_FORMAT_ARGB8888_PREMULTIPLIED:
        case LV_COLOR_FORMAT_XRGB8888:
        case LV_COLOR_FORMAT_ARGB1555:
        case LV_COLOR_FORMAT_ARGB4444:
        /* 8-bit formats */
        case LV_COLOR_FORMAT_A8:
        /* Indexed formats (palette handling not implemented, fallback) */
        case LV_COLOR_FORMAT_L8:
        case LV_COLOR_FORMAT_I8:
        case LV_COLOR_FORMAT_I1:
        case LV_COLOR_FORMAT_I2:
        case LV_COLOR_FORMAT_I4:
            return true;
        default:
            return false;
    }
}

bool artvg_src_fmt_supported(lv_color_format_t cf)
{
    switch(cf) {
        case LV_COLOR_FORMAT_RAW:
        /* RGB formats */
        case LV_COLOR_FORMAT_RGB565:
        case LV_COLOR_FORMAT_RGB565_SWAPPED:
        case LV_COLOR_FORMAT_RGB888:
        /* ARGB formats */
        case LV_COLOR_FORMAT_ARGB8888:
        case LV_COLOR_FORMAT_ARGB8888_PREMULTIPLIED:
        case LV_COLOR_FORMAT_XRGB8888:
        case LV_COLOR_FORMAT_ARGB1555:
        case LV_COLOR_FORMAT_ARGB4444:
        /* 8-bit formats */
        case LV_COLOR_FORMAT_A8:
        /* YUV formats */
        case LV_COLOR_FORMAT_I420:
        case LV_COLOR_FORMAT_I422:
        case LV_COLOR_FORMAT_I444:
        case LV_COLOR_FORMAT_I400:
        case LV_COLOR_FORMAT_NV12:
        case LV_COLOR_FORMAT_NV21:
        case LV_COLOR_FORMAT_YUY2:
        case LV_COLOR_FORMAT_UYVY:
            return true;
        default:
            return false;
    }
}

enum mpp_pixel_format lv_fmt_to_mpp_fmt(lv_color_format_t cf)
{
    switch(cf) {
        /* RGB formats */
        case LV_COLOR_FORMAT_RGB565:
            return MPP_FMT_RGB_565;
        case LV_COLOR_FORMAT_RGB565_SWAPPED:
            return MPP_FMT_BGR_565;
        case LV_COLOR_FORMAT_RGB888:
            return MPP_FMT_RGB_888;
        /* ARGB formats */
        case LV_COLOR_FORMAT_ARGB8888:
        case LV_COLOR_FORMAT_ARGB8888_PREMULTIPLIED:
            return MPP_FMT_ARGB_8888;
        case LV_COLOR_FORMAT_XRGB8888:
            return MPP_FMT_XRGB_8888;
        case LV_COLOR_FORMAT_ARGB1555:
            return MPP_FMT_ARGB_1555;
        case LV_COLOR_FORMAT_ARGB4444:
            return MPP_FMT_ARGB_4444;
        /* 8-bit formats */
        case LV_COLOR_FORMAT_A8:
            return MPP_FMT_A8;
        /* YUV formats */
        case LV_COLOR_FORMAT_I420:
            return MPP_FMT_YUV420P;
        case LV_COLOR_FORMAT_I422:
            return MPP_FMT_YUV422P;
        case LV_COLOR_FORMAT_I444:
            return MPP_FMT_YUV444P;
        case LV_COLOR_FORMAT_I400:
            return MPP_FMT_YUV400;
        case LV_COLOR_FORMAT_NV12:
            return MPP_FMT_NV12;
        case LV_COLOR_FORMAT_NV21:
            return MPP_FMT_NV21;
        case LV_COLOR_FORMAT_YUY2:
            return MPP_FMT_YUYV;
        case LV_COLOR_FORMAT_UYVY:
            return MPP_FMT_UYVY;
        default:
            LV_LOG_ERROR("unsupported format:%d", cf);
            return MPP_FMT_RGB_565;
    }
}

int lv_artvg_mpp_buf_init(struct mpp_buf *buf,
                          const lv_draw_buf_t *draw_buf)
{
    buf->flags = 0;

#if LV_USE_DRAW_ARTVG_BUF_HANDLER
    if(draw_buf->dma_fd > 0) {
        buf->stride[0]   = draw_buf->header.stride;
        buf->size.width  = draw_buf->header.w;
        buf->size.height = draw_buf->header.h;
        buf->format      = lv_fmt_to_mpp_fmt(draw_buf->header.cf);
        buf->buf_type    = MPP_PHY_ADDR;
        buf->phy_addr[0] = draw_buf->dma_phy_addr;
        return 0;
    }
#endif

    if(lv_fmt_is_mpp_buf(draw_buf->header.flags)) {
        mpp_decoder_data_t *mpp = (mpp_decoder_data_t *)draw_buf;
        *buf = mpp->dec_buf;
        return 0;
    }

    const uint8_t *data = (const uint8_t *)draw_buf->data;
    uint32_t phy_addr = lv_artvg_drm_disp_buf_phy_addr(data);
    if(phy_addr != 0) {
        buf->stride[0]   = draw_buf->header.stride;
        buf->size.width  = draw_buf->header.w;
        buf->size.height = draw_buf->header.h;
        buf->format      = lv_fmt_to_mpp_fmt(draw_buf->header.cf);
        buf->buf_type    = MPP_PHY_ADDR;
        buf->phy_addr[0] = phy_addr;
        return 0;
    }

    LV_LOG_WARN("[MPP_BUF] No DMA-BUF source, reject VG task: data=%p flags=%d",
                (void*)data, draw_buf->header.flags);
    return -1;
}

void lv_artvg_mpp_buf_set_crop(struct mpp_buf *buf,
                                const lv_area_t *clip_area)
{
    if(clip_area) {
        buf->crop_en     = 1;
        buf->crop.x      = clip_area->x1;
        buf->crop.y      = clip_area->y1;
        buf->crop.width  = lv_area_get_width(clip_area);
        buf->crop.height = lv_area_get_height(clip_area);
    }
    else {
        buf->crop_en = 0;
    }
}

int lv_artvg_mpp_buf_init_layer(struct mpp_buf *buf,
                                const lv_draw_buf_t *draw_buf,
                                const lv_area_t *draw_area,
                                const lv_area_t *layer_area)
{
    lv_area_t clip;
    lv_area_copy(&clip, draw_area);
    lv_area_move(&clip, -layer_area->x1, -layer_area->y1);
    if(lv_artvg_mpp_buf_init(buf, draw_buf) != 0)
        return -1;
    lv_artvg_mpp_buf_set_crop(buf, &clip);
    return 0;
}

void lv_artvg_mpp_buf_deinit(struct mpp_buf *buf)
{
    return;
}

bool lv_artvg_draw_buf_supported(const lv_draw_buf_t *draw_buf)
{
    const uint8_t *data = (const uint8_t *)draw_buf->data;
    uint32_t phy_addr = lv_artvg_drm_disp_buf_phy_addr(data);

    if (phy_addr) {
        return true;
    }

    if (lv_fmt_is_mpp_buf(draw_buf->header.flags)) {
        return true;
    }

#if LV_USE_DRAW_ARTVG_BUF_HANDLER
    if (draw_buf->dma_fd > 0) {
        return true;
    }
#endif

    return false;
}

bool lv_artvg_blend_mode_supported(lv_blend_mode_t mode)
{
    switch(mode) {
        case LV_BLEND_MODE_NORMAL:
        case LV_BLEND_MODE_ADDITIVE:
        case LV_BLEND_MODE_SUBTRACTIVE:
        case LV_BLEND_MODE_MULTIPLY:
            return true;
        case LV_BLEND_MODE_DIFFERENCE:
        default:
            return false;
    }
    return false;
}

artvg_pixel_op_t lv_blend_mode_to_artvg_blend(lv_blend_mode_t mode)
{
    switch(mode) {
        case LV_BLEND_MODE_ADDITIVE:    return ARTVG_PIXEL_OP_ADD;
        case LV_BLEND_MODE_SUBTRACTIVE: return ARTVG_PIXEL_OP_SUBTRACT;
        case LV_BLEND_MODE_MULTIPLY:    return ARTVG_PIXEL_OP_MULTIPLY;
        case LV_BLEND_MODE_NORMAL:
        default:                        return ARTVG_PIXEL_OP_NONE;
    }
}

/* Linear gradient point computation, projected to bounding box */
static void lv_linear_gradient_points_compute(int32_t offset_x,
                                              int32_t offset_y,
                                              int32_t w, int32_t h,
                                              const lv_grad_dsc_t *grad_dsc,
                                              artvg_point_t *start,
                                              artvg_point_t *end)
{
    int32_t x0 = lv_pct_to_px(grad_dsc->params.linear.start.x, w);
    int32_t y0 = lv_pct_to_px(grad_dsc->params.linear.start.y, h);
    int32_t x1 = lv_pct_to_px(grad_dsc->params.linear.end.x,   w);
    int32_t y1 = lv_pct_to_px(grad_dsc->params.linear.end.y,   h);

    float dx = x1 - x0;
    float dy = y1 - y0;

    if(dx == 0 && dy == 0) {
        start->x = 0;
        start->y = 0;
        end->x   = w;
        end->y   = 0;
        return;
    }

    float t_min = -INFINITY;
    float t_max = INFINITY;

    if(dx > 0) {
        t_min = fmaxf(t_min, (0 - x0) / dx);
        t_max = fminf(t_max, (w - x0) / dx);
    } else if(dx < 0) {
        t_min = fmaxf(t_min, (w - x0) / dx);
        t_max = fminf(t_max, (0 - x0) / dx);
    } else {
        if(x0 < 0 || x0 > w) {
            start->x = 0;
            start->y = 0;
            end->x   = w;
            end->y   = 0;
            return;
        }
    }

    if(dy > 0) {
        t_min = fmaxf(t_min, (0 - y0) / dy);
        t_max = fminf(t_max, (h - y0) / dy);
    } else if(dy < 0) {
        t_min = fmaxf(t_min, (h - y0) / dy);
        t_max = fminf(t_max, (0 - y0) / dy);
    } else {
        if(y0 < 0 || y0 > h) {
            start->x = 0;
            start->y = 0;
            end->x   = w;
            end->y   = 0;
            return;
        }
    }

    float t0 = t_min;
    float t1 = t_max;
    if(t0 == t1) {
        start->x = 0;
        start->y = 0;
        end->x   = w;
        end->y   = 0;
        return;
    }

    float start_x_f = x0 + t0 * dx;
    float start_y_f = y0 + t0 * dy;
    float end_x_f   = x0 + t1 * dx;
    float end_y_f   = y0 + t1 * dy;

    start->x = (int32_t)roundf(start_x_f) + offset_x;
    start->y = (int32_t)roundf(start_y_f) + offset_y;
    end->x   = (int32_t)roundf(end_x_f) + offset_x;
    end->y   = (int32_t)roundf(end_y_f) + offset_y;
}

void lv_artvg_gradient_init(artvg_gradient_t *gradient,
                             const lv_grad_dsc_t *grad_dsc,
                             lv_color_t color,
                             int32_t offset_x, int32_t offset_y,
                             int32_t coords_w, int32_t coords_h,
                             uint8_t stops_opa)
{
    lv_memzero(gradient, sizeof(*gradient));

    if(grad_dsc && grad_dsc->dir != LV_GRAD_DIR_NONE) {
        gradient->count = grad_dsc->stops_count;
        for(uint32_t i = 0; i < gradient->count; i++) {
            gradient->colors[i] = lv_color_to_argb8888(grad_dsc->stops[i].color, stops_opa);
            gradient->stops[i] = grad_dsc->stops[i].frac;
        }

        gradient->spread = lv_grad_extend_to_spread(grad_dsc->extend);
        gradient->precision = ARTVG_GRADIENT_PRECISION_256;

        switch(grad_dsc->dir) {
            case LV_GRAD_DIR_HOR:
                gradient->start.x = offset_x;
                gradient->start.y = 0;
                gradient->end.x = offset_x + coords_w;
                gradient->end.y = 0;
                break;
            case LV_GRAD_DIR_VER:
                gradient->start.x = 0;
                gradient->start.y = offset_y;
                gradient->end.x = 0;
                gradient->end.y = offset_y + coords_h;
                break;
            case LV_GRAD_DIR_LINEAR:
                lv_linear_gradient_points_compute(offset_x, offset_y,
                                                  coords_w, coords_h,
                                                  grad_dsc, &gradient->start, &gradient->end);
                break;
            default:
                break;
        }
    } else {
        gradient->count = 1;
        gradient->colors[0] = lv_color_to_argb8888(color, LV_OPA_COVER);
        gradient->stops[0] = 0;
    }
}

void lv_artvg_path_flush_and_cache(artvg_t *vg,
                                    lv_artvg_cache_t *cache,
                                    lv_artvg_path_t *lpath)
{
    artvg_flush(vg);
#if !LV_USE_DRAW_ARTVG_SYNC
    uint32_t batch_id;
    artvg_get_flush_batch(vg, &batch_id);
    lv_artvg_cache_add(cache, lpath, batch_id, lv_artvg_cache_path_destory_cb, NULL);
#else
    LV_UNUSED(cache);
    artvg_wait_finish(vg);
    lv_artvg_path_destroy(lpath);
#endif
}

#endif /* LV_USE_DRAW_ARTVG */
