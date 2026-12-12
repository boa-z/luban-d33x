/**
 * @file lv_artvg_cache.h
 *
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef LV_ARTVG_CACHE_H
#define LV_ARTVG_CACHE_H

#ifdef __cplusplus
extern "C" {
#endif

#include "lv_draw_artvg.h"

#if LV_USE_DRAW_ARTVG
#if !LV_USE_DRAW_ARTVG_SYNC

typedef struct _lv_artvg_cache_t lv_artvg_cache_t;

typedef void (*lv_artvg_cache_free_cb_t)(void *ptr, void *user_data);

/**
 * @brief Resource cache item structure
 */
typedef struct _lv_artvg_cache_item_t {
    struct _lv_artvg_cache_item_t *next;
    void *ptr;
    uint32_t batch_id;
    lv_artvg_cache_free_cb_t free_cb;
    void *user_data;
} lv_artvg_cache_item_t;

struct _lv_artvg_cache_t {
    lv_artvg_cache_item_t *head;
    lv_artvg_cache_item_t *tail;
    artvg_t *vg;
};

lv_artvg_cache_t *lv_artvg_cache_create(artvg_t *vg);

void lv_artvg_cache_destroy(lv_artvg_cache_t *cache);

void lv_artvg_cache_add(lv_artvg_cache_t *cache, void *ptr, uint32_t batch_id,
                        lv_artvg_cache_free_cb_t free_cb, void *user_data);

/* Frees the resources of the completed batches and reports the newest completed
 * batch id, 0 when the driver did not answer */
uint32_t lv_artvg_cache_cleanup(lv_artvg_cache_t *cache);

void lv_artvg_cache_cleanup_all(lv_artvg_cache_t *cache);

void lv_artvg_cache_path_destory_cb(void *ptr, void *user_data);

void lv_artvg_cache_image_decoder_close_cb(void *ptr, void *user_data);

void lv_artvg_mask_image_destory_cb(void *ptr, void *user_data);

void lv_artvg_font_cache_release_cb(void *ptr, void *user_data);

#endif /* !LV_USE_DRAW_ARTVG_SYNC */
#endif /* LV_USE_DRAW_ARTVG */

#ifdef __cplusplus
} /*extern "C"*/
#endif

#endif /* LV_ARTVG_CACHE_H */
