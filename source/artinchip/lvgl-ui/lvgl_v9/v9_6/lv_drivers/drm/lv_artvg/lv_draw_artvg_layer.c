/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  ZeQuan Liang <zequan.liang@artinchip.com>
 */

/*
 * ARTVG LAYER Task
 * ================
 *
 * A LAYER task composites the intermediate layer's draw_buf, so that buffer is the
 * src buffer of the GPU operation. LVGL frees it in cleanup_task() as soon as the
 * task is FINISHED, so the task must not be reported finished while the GPU is
 * still reading it. This path therefore waits for the GPU before returning, in
 * both drawing modes.
 *
 * Flow:
 *   artvg_execute_drawing()
 *     └─ lv_draw_artvg_layer()
 *         ├─ lv_draw_artvg_img()  →  artvg_flush()  (submit to GPU)
 *         └─ artvg_wait_finish()        ←  sync before return
 *   task → FINISHED                     (buffer safe to recycle)
 *
 * VG-Lite uses the same pattern: lv_draw_vg_lite_layer() → lv_vg_lite_finish().
 */

#include "lv_draw_artvg.h"
#include "lv_draw_buf_artvg.h"
#include "src/image/lv_image_decoder_private.h"

#if LV_USE_DRAW_ARTVG
#if LV_USE_DRAW_ARTVG_LAYER

static bool artvg_apply_mask(lv_draw_task_t *t,
                             const lv_draw_image_dsc_t *draw_dsc,
                             lv_layer_t *layer_to_draw);

void lv_draw_artvg_layer(lv_draw_task_t *t, const lv_draw_image_dsc_t *draw_dsc,
                         const lv_area_t *coords)
{
    lv_layer_t *layer_to_draw = (lv_layer_t *)draw_dsc->src;

    if(layer_to_draw->draw_buf == NULL) return;

    if(draw_dsc->bitmap_mask_src) {
        bool visible = artvg_apply_mask(t, draw_dsc, layer_to_draw);
        if(!visible) return;
    }

    lv_draw_image_dsc_t layer_draw_dsc = *draw_dsc;
    layer_draw_dsc.src = layer_to_draw->draw_buf;
    layer_draw_dsc.header.flags |= LV_IMAGE_FLAGS_USER4; /* already decoded */

    lv_draw_artvg_img(t, &layer_draw_dsc, coords);

    // lv_draw_artvg_unit_t *draw_artvg_unit = (lv_draw_artvg_unit_t *)t->draw_unit;
    // artvg_wait_finish(draw_artvg_unit->vg);
}

static bool artvg_apply_mask(lv_draw_task_t *t,
                             const lv_draw_image_dsc_t *draw_dsc,
                             lv_layer_t *layer_to_draw)
{
    lv_draw_artvg_unit_t *artvg_unit = (lv_draw_artvg_unit_t *)t->draw_unit;
    artvg_t *vg = artvg_unit->vg;

    if(!vg) {
        LV_LOG_WARN("artvg device is NULL");
        return true;
    }

    lv_draw_buf_t *image_draw_buf = layer_to_draw->draw_buf;

    lv_image_decoder_dsc_t mask_dsc;
    lv_result_t decoder_res = lv_image_decoder_open(&mask_dsc, draw_dsc->bitmap_mask_src, NULL);
    if(decoder_res != LV_RESULT_OK || mask_dsc.decoded == NULL) {
        if(decoder_res == LV_RESULT_OK) lv_image_decoder_close(&mask_dsc);
        LV_LOG_WARN("Could not open the mask. The mask is not applied.");
        return true;
    }

    const lv_draw_buf_t *mask_buf = mask_dsc.decoded;
    if(mask_buf->header.cf != LV_COLOR_FORMAT_A8) {
        LV_LOG_WARN("Mask image must be A8/L8 format, got %d", mask_buf->header.cf);
        lv_image_decoder_close(&mask_dsc);
        return true;
    }

    lv_area_t image_area;
    lv_area_t mask_area;
    image_area = draw_dsc->image_area;
    lv_area_set(&mask_area, 0, 0, mask_buf->header.w - 1, mask_buf->header.h - 1);
    lv_area_align(&image_area, &mask_area, LV_ALIGN_CENTER, 0, 0);

    image_area = layer_to_draw->buf_area;

    lv_area_t masked_area;
    if(!_lv_area_intersect(&masked_area, &mask_area, &image_area)) {
        lv_image_decoder_close(&mask_dsc);
        return false;
    }

    lv_area_t side_area = {0};
    artvg_error_t err;

    struct mpp_buf image_buf = {0};
    if(lv_artvg_mpp_buf_init(&image_buf, image_draw_buf) != 0) {
        LV_LOG_WARN("artvg task rejected: buffer is not DMA-BUF");
        lv_image_decoder_close(&mask_dsc);
        return false;
    }

    /* Top area */
    side_area.x1 = 0;
    side_area.y1 = 0;
    side_area.x2 = image_draw_buf->header.w - 1;
    side_area.y2 = masked_area.y1 - 1 - image_area.y1;
    if(side_area.y2 >= side_area.y1) {
        lv_artvg_mpp_buf_set_crop(&image_buf, &side_area);
        err = artvg_clear(vg, &image_buf, 0x00000000);
        if(err != ARTVG_SUCCESS) {
            LV_LOG_WARN("artvg_clear top area failed: %d", err);
        }
    }

    side_area.y1 = masked_area.y2 + 1 - image_area.y1;
    side_area.y2 = image_draw_buf->header.h - 1;
    if(side_area.y2 >= side_area.y1) {
        lv_artvg_mpp_buf_set_crop(&image_buf, &side_area);
        err = artvg_clear(vg, &image_buf, 0x00000000);
        if(err != ARTVG_SUCCESS) {
            LV_LOG_WARN("artvg_clear bottom area failed: %d", err);
        }
    }

    side_area.y1 = 0;
    side_area.x1 = 0;
    side_area.x2 = masked_area.x1 - 1 - image_area.x1;
    side_area.y2 = image_draw_buf->header.h - 1;
    if(side_area.x2 >= side_area.x1) {
        lv_artvg_mpp_buf_set_crop(&image_buf, &side_area);
        err = artvg_clear(vg, &image_buf, 0x00000000);
        if(err != ARTVG_SUCCESS) {
            LV_LOG_WARN("artvg_clear left area failed: %d", err);
        }
    }

    side_area.x1 = masked_area.x2 + 1 - image_area.x1;
    side_area.x2 = image_draw_buf->header.w - 1;
    if(side_area.x2 >= side_area.x1) {
        lv_artvg_mpp_buf_set_crop(&image_buf, &side_area);
        err = artvg_clear(vg, &image_buf, 0x00000000);
        if(err != ARTVG_SUCCESS) {
            LV_LOG_WARN("artvg_clear right area failed: %d", err);
        }
    }

    image_buf.crop_en = 1;
    image_buf.crop.x = masked_area.x1 - image_area.x1;
    image_buf.crop.y = masked_area.y1 - image_area.y1;
    image_buf.crop.width = lv_area_get_width(&masked_area);
    image_buf.crop.height = lv_area_get_height(&masked_area);

    struct mpp_buf mask_mpp = {0};
    if(lv_artvg_mpp_buf_init(&mask_mpp, mask_buf) != 0) {
        LV_LOG_WARN("artvg task rejected: buffer is not DMA-BUF");
        artvg_flush(vg);
        artvg_wait_finish(vg);
        lv_image_decoder_close(&mask_dsc);
        return false;
    }

    mask_mpp.crop_en = 1;
    mask_mpp.crop.x = masked_area.x1 - mask_area.x1;
    mask_mpp.crop.y = masked_area.y1 - mask_area.y1;
    mask_mpp.crop.width = lv_area_get_width(&masked_area);
    mask_mpp.crop.height = lv_area_get_height(&masked_area);

    err = artvg_blit(vg, &image_buf, &image_buf, &mask_mpp, NULL, NULL);
    if(err != ARTVG_SUCCESS) {
        LV_LOG_WARN("artvg_blit for mask failed: %d", err);
        artvg_flush(vg);
        artvg_wait_finish(vg);
        lv_image_decoder_close(&mask_dsc);
        return false;
    }

    artvg_flush(vg);
#if !LV_USE_DRAW_ARTVG_SYNC
    uint32_t batch_id;
    artvg_get_flush_batch(vg, &batch_id);
    lv_image_decoder_dsc_t *decoder_dsc_ptr = (lv_image_decoder_dsc_t *)lv_malloc(sizeof(lv_image_decoder_dsc_t));
    lv_memcpy(decoder_dsc_ptr, &mask_dsc, sizeof(lv_image_decoder_dsc_t));
    lv_artvg_cache_add(artvg_unit->resource_cache, decoder_dsc_ptr, batch_id, lv_artvg_cache_image_decoder_close_cb, NULL);
#else
    artvg_wait_finish(vg);
    lv_image_decoder_close(&mask_dsc);
#endif
    lv_artvg_mpp_buf_deinit(&image_buf);
    lv_artvg_mpp_buf_deinit(&mask_mpp);
    return true;
}

#endif /* LV_USE_DRAW_ARTVG_LAYER */
#endif /* LV_USE_DRAW_ARTVG */
