/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "lv_artvg_cache.h"
#include "artvg.h"
#include "src/draw/lv_draw_image_private.h"
#include "src/image/lv_image_decoder_private.h"
#include "src/misc/cache/lv_cache.h"

#if LV_USE_DRAW_ARTVG
#if !LV_USE_DRAW_ARTVG_SYNC

lv_artvg_cache_t *lv_artvg_cache_create(artvg_t *vg)
{
    LV_ASSERT_NULL(vg);

    lv_artvg_cache_t *cache = lv_malloc_zeroed(sizeof(lv_artvg_cache_t));
    LV_ASSERT_MALLOC(cache);
    if(!cache) {
        return NULL;
    }

    cache->vg = vg;

    return cache;
}

void lv_artvg_cache_destroy(lv_artvg_cache_t *cache)
{
    if(!cache) {
        return;
    }

    lv_artvg_cache_cleanup_all(cache);

    cache->vg = NULL;

    lv_free(cache);
}

void lv_artvg_cache_add(lv_artvg_cache_t *cache, void *ptr, uint32_t batch_id,
                        lv_artvg_cache_free_cb_t free_cb, void *user_data)
{
    LV_ASSERT_NULL(cache);
    LV_ASSERT_NULL(ptr);
    LV_ASSERT_NULL(free_cb);

    lv_artvg_cache_item_t *item = lv_malloc_zeroed(sizeof(lv_artvg_cache_item_t));
    if(item == NULL) {
        LV_LOG_ERROR("cache item alloc failed");
        return;
    }

    item->ptr = ptr;
    item->batch_id = batch_id;
    item->free_cb = free_cb;
    item->user_data = user_data;

    /* Only the render thread appends, so nobody else competes for the tail */
    lv_artvg_cache_item_t *tail = cache->tail;
    if(tail == NULL) {
        cache->tail = item;
        __atomic_store_n(&cache->head, item, __ATOMIC_RELEASE);
    } else {
        __atomic_store_n(&tail->next, item, __ATOMIC_RELEASE);
        cache->tail = item;
    }

    LV_LOG_TRACE("cache add: ptr=%p, batch_id=%" LV_PRIu32, ptr, batch_id);
}

uint32_t lv_artvg_cache_cleanup(lv_artvg_cache_t *cache)
{
    LV_ASSERT_NULL(cache);

    uint32_t completed_batch = 0;
    if(artvg_get_completed_batch(cache->vg, &completed_batch) != ARTVG_SUCCESS) {
        return 0;
    }

    lv_artvg_cache_item_t *head = __atomic_load_n(&cache->head, __ATOMIC_ACQUIRE);
    if(head == NULL) {
        return completed_batch;
    }

    /* The newest entry is never unlinked, the render thread may still append to it */
    lv_artvg_cache_item_t *next;
    while((next = __atomic_load_n(&head->next, __ATOMIC_ACQUIRE)) != NULL) {
        bool completed = false;
        artvg_batch_completed(cache->vg, head->batch_id, completed_batch, &completed);
        if(!completed) {
            return completed_batch;  /* later entries carry newer batches, also not ready */
        }

        head->free_cb(head->ptr, head->user_data);

        LV_LOG_TRACE("cache cleanup: ptr=%p, batch_id=%" LV_PRIu32 " (completed)",
                     head->ptr, head->batch_id);

        __atomic_store_n(&cache->head, next, __ATOMIC_RELEASE);
        lv_free(head);
        head = next;
    }

    return completed_batch;
}

void lv_artvg_cache_cleanup_all(lv_artvg_cache_t *cache)
{
    LV_ASSERT_NULL(cache);

    lv_artvg_cache_item_t *item = __atomic_exchange_n(&cache->head, NULL, __ATOMIC_ACQ_REL);
    cache->tail = NULL;

    while(item) {
        if(item->free_cb && item->ptr) {
            item->free_cb(item->ptr, item->user_data);
        }

        lv_artvg_cache_item_t *tmp = item;
        item = __atomic_load_n(&item->next, __ATOMIC_ACQUIRE);
        lv_free(tmp);
    }

    LV_LOG_TRACE("cache cleanup all: freed all resources");
}

void lv_artvg_cache_path_destory_cb(void *ptr, void *user_data)
{
    lv_artvg_path_t * path = (lv_artvg_path_t *)ptr;
    lv_artvg_path_destroy(path);
}

void lv_artvg_cache_image_decoder_close_cb(void *ptr, void *user_data)
{
    lv_image_decoder_dsc_t *decoder_dsc_ptr = (lv_image_decoder_dsc_t *)ptr;

    lv_image_decoder_close(decoder_dsc_ptr);
    lv_free(decoder_dsc_ptr);
}

void lv_artvg_mask_image_destory_cb(void *ptr, void *user_data)
{
    struct mpp_buf *mask_buf = (struct mpp_buf *)ptr;
    artvg_t *vg = (artvg_t *)user_data;

    artvg_free(vg, mask_buf);
}

void lv_artvg_font_cache_release_cb(void *ptr, void *user_data)
{
    lv_cache_entry_t *entry = ptr;
    lv_cache_t *cache = user_data;
    lv_cache_release(cache, entry, NULL);
}

#endif /* !LV_USE_DRAW_ARTVG_SYNC */
#endif /* LV_USE_DRAW_ARTVG */
