/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  ZeQuan Liang <zequan.liang@artinchip.com>
 */

#ifndef LV_DRAW_ARTVG_H
#define LV_DRAW_ARTVG_H

#ifdef __cplusplus
extern "C" {
#endif

#include "lvgl.h"

/* The DMA-BUF draw buffer handlers back every LVGL draw buffer on this
 * platform, including the mpp_disp display buffers and the FreeType glyph
 * cache, so they are not tied to the ArtVG draw unit being enabled. */
#define LV_USE_DRAW_ARTVG_BUF_HANDLER        1
#if LV_USE_DRAW_ARTVG_BUF_HANDLER && !LV_USE_DRAW_BUF_DMA
#error "LV_USE_DRAW_ARTVG_BUF_HANDLER requires LV_USE_DRAW_BUF_DMA, please define it in lv_conf.h"
#endif

#if LV_USE_DRAW_ARTVG_BUF_HANDLER
#define LV_USE_DRAW_ARTVG_FONT_BUF_HANDLER   1
#ifdef LV_USE_DRAW_ARTVG_FONT_BUF_HANDLER
#define LV_ARTVG_FONT_POOL_BUCKET(size, count)  { (size), (count) }
#define LV_ARTVG_FONT_POOL_BUCKETS \
    LV_ARTVG_FONT_POOL_BUCKET(256, 128), \
    LV_ARTVG_FONT_POOL_BUCKET(512, 64), \
    LV_ARTVG_FONT_POOL_BUCKET(768, 48), \
    LV_ARTVG_FONT_POOL_BUCKET(1536, 40)
#endif /* LV_USE_DRAW_ARTVG_FONT_BUF_HANDLER */
#endif /* LV_USE_DRAW_ARTVG_BUF_HANDLER */

#if LV_USE_DRAW_ARTVG

/*
 * ArtVG Draw Task Type Configuration
 * Set to 1 to enable, 0 to disable (falls back to software rendering)
 */
#define LV_USE_DRAW_ARTVG_FILL        1
#define LV_USE_DRAW_ARTVG_ARC         1
#define LV_USE_DRAW_ARTVG_LINE        1
#define LV_USE_DRAW_ARTVG_TRIANGLE    1
#define LV_USE_DRAW_ARTVG_BORDER      1
#if LV_USE_DRAW_ARTVG_BORDER
#define LV_USE_DRAW_ARTVG_BOX_SHADOW  0
#endif
#define LV_USE_DRAW_ARTVG_MASK_RECT   1
#define LV_USE_DRAW_ARTVG_IMAGE       1
#define LV_USE_DRAW_ARTVG_LAYER       1
#define LV_USE_DRAW_ARTVG_LABEL       0
#define LV_USE_DRAW_ARTVG_LETTER      0
#if LV_USE_VECTOR_GRAPHIC
#define LV_USE_DRAW_ARTVG_VECTOR      1
#define LV_USE_DRAW_ARTVG_STROKE_CACHE 1
#endif

#ifndef LV_USE_DRAW_ARTVG_LOTTIE
#define LV_USE_DRAW_ARTVG_LOTTIE             0
#endif

#ifndef LV_USE_DRAW_ARTVG_SYNC
#define LV_USE_DRAW_ARTVG_SYNC               1
#endif
#define LV_USE_DRAW_ARTVG_BITMAP_FONT_CACHE  0

#define LV_ARTVG_ASYNC (LV_USE_OS && !LV_USE_DRAW_ARTVG_SYNC)

#if !LV_USE_DRAW_ARTVG_SYNC
#define LV_USE_DRAW_ARTVG_IMAGE_CACHE_ASYNC 0
#endif

#if LV_USE_DRAW_ARTVG_BITMAP_FONT_CACHE
#define LV_ARTVG_BITMAP_FONT_CACHE_CNT 256
#endif

#include "artvg.h"
#include "src/osal/lv_os_private.h"
#include "src/draw/lv_draw_private.h"
#include "src/misc/lv_area_private.h"

/* Forward declarations for circular include protection */
typedef struct _lv_artvg_cache_t lv_artvg_cache_t;
typedef struct _lv_artvg_path_t lv_artvg_path_t;
typedef struct _lv_draw_artvg_unit_t lv_draw_artvg_unit_t;

#include "lv_draw_artvg_utils.h"

#if LV_USE_DRAW_ARTVG_BITMAP_FONT_CACHE
#include "lv_artvg_bitmap_font_cache.h"
#endif

#if LV_USE_DRAW_ARTVG_BUF_HANDLER
#include "lv_draw_buf_artvg.h"
#include "lv_artvg_cache_flush.h"
#endif

#if LV_USE_DRAW_ARTVG_LABEL
#include "lv_draw_artvg_label.h"
#endif

#include "lv_artvg_path.h"

#if !LV_USE_DRAW_ARTVG_SYNC
#include "lv_artvg_cache.h"
#endif

#if LV_USE_DRAW_ARTVG_STROKE_CACHE
#include "lv_artvg_stroke.h"
#endif

#if LV_ARTVG_ASYNC
#define ARTVG_TASK_FOR_RENDER_RING_SIZE 32

typedef struct artvg_task_gpu_queue_t {
    uint32_t batch_id;
    void *head;
    void *tail;
} artvg_task_gpu_queue_t;

typedef struct artvg_task_for_render_ring_t {
    lv_draw_task_t *slots[ARTVG_TASK_FOR_RENDER_RING_SIZE];
    volatile uint32_t head;
    volatile uint32_t tail;
} artvg_task_for_render_ring_t;
#endif

/* Draw unit structure */
typedef struct _lv_draw_artvg_unit_t {
    lv_draw_unit_t base_unit;
    lv_draw_task_t *task_act;
#if LV_ARTVG_ASYNC
    artvg_task_for_render_ring_t task_for_render_ring;
    artvg_task_gpu_queue_t task_gpu_queue;
#endif
#if LV_USE_OS
    lv_thread_t thread;
    lv_thread_sync_t sync;
    volatile bool inited;
    volatile bool exit_status;
#endif
    artvg_t *vg;
    lv_artvg_cache_t *resource_cache;
#if LV_USE_DRAW_ARTVG_BITMAP_FONT_CACHE
    lv_cache_t *bitmap_font_cache;  /* LRU cache for bitmap font glyphs */
#endif
#if LV_USE_DRAW_ARTVG_STROKE_CACHE
    lv_cache_t *stroke_cache;
#endif
} lv_draw_artvg_unit_t;

/* Global ArtVG unit instance (used by DMA buffer allocator) */
extern lv_draw_artvg_unit_t *s_artvg_unit;

void lv_draw_artvg_init(void);

void lv_draw_artvg_deinit(void);

void lv_draw_artvg_fill(lv_draw_task_t *t, const lv_draw_fill_dsc_t *dsc,
                       const lv_area_t *coords);

void lv_draw_artvg_fake(lv_draw_task_t *t, const lv_area_t *coords,
                        int32_t radius, uint32_t argb);

void lv_draw_artvg_arc(lv_draw_task_t *t, const lv_draw_arc_dsc_t *dsc,
                       const lv_area_t *coords);

void lv_draw_artvg_line(lv_draw_task_t *t, const lv_draw_line_dsc_t *dsc);

void lv_draw_artvg_border(lv_draw_task_t *t, const lv_draw_border_dsc_t *dsc,
                           const lv_area_t *coords);

void lv_draw_artvg_box_shadow(lv_draw_task_t *t, const lv_draw_box_shadow_dsc_t *dsc,
                               const lv_area_t *coords);

void lv_draw_artvg_mask_rect(lv_draw_task_t *t, const lv_draw_mask_rect_dsc_t *dsc,
                              const lv_area_t *coords);

void lv_draw_artvg_img(lv_draw_task_t *t, const lv_draw_image_dsc_t *draw_dsc,
                       const lv_area_t *coords);

void lv_draw_artvg_layer(lv_draw_task_t *t, const lv_draw_image_dsc_t *draw_dsc,
                         const lv_area_t *coords);

void lv_draw_artvg_triangle(lv_draw_task_t *t, const lv_draw_triangle_dsc_t *dsc);

void lv_draw_artvg_vector(lv_draw_task_t *t, const lv_draw_vector_dsc_t *dsc);

void lv_draw_artvg_rotate(const void *src_buf, void *dest_buf, int32_t src_width, int32_t src_height,
                          int32_t src_stride, int32_t dest_stride, lv_display_rotation_t rotation,
                          lv_color_format_t cf);

void lv_draw_artvg_buf_clear(lv_draw_buf_t * draw_buf, const lv_area_t * a);

#endif /* LV_USE_DRAW_ARTVG */

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* LV_DRAW_ARTVG_H */
