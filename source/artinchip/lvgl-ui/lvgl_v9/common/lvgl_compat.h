/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef LVGL_COMPAT_H
#define LVGL_COMPAT_H

#include <string.h>

#include "lvgl.h"

#include "src/core/lv_global.h"
#include "src/misc/cache/lv_cache.h"

/* LVGL 9.5 moved the decoder internals into private headers; 9.1 keeps them in the
 * public ones, so only 9.5 needs the extra includes. 9.6 moved the image decoder
 * private header from draw/ to image/. */
#if LVGL_VERSION_MINOR >= 6
#include "src/osal/lv_os_private.h"
#include "src/draw/lv_draw_image_private.h"
#include "src/image/lv_image_decoder_private.h"
#elif LVGL_VERSION_MINOR >= 5
#include "src/osal/lv_os_private.h"
#include "src/draw/lv_draw_image_private.h"
#include "src/draw/lv_image_decoder_private.h"
#else
#include "src/osal/lv_os.h"
#endif

/* 9.5 hands the decoder info callback the decoder descriptor, 9.1 hands it the image
 * source directly. */
#if LVGL_VERSION_MINOR >= 5
#define LV_MPP_DEC_INFO_ARGS   lv_image_decoder_t *decoder, lv_image_decoder_dsc_t *dsc, lv_image_header_t *header
#define LV_MPP_DEC_INFO_SRC    ((const void *)(dsc)->src)
#else
#define LV_MPP_DEC_INFO_ARGS   lv_image_decoder_t *decoder, const void *src, lv_image_header_t *header
#define LV_MPP_DEC_INFO_SRC    ((const void *)src)
#endif

/* 9.5 compares a file suffix including its terminator, 9.1 compared the prefix only. */
static inline bool lv_mpp_dec_suffix_is(const char *ptr, const char *suffix, size_t len)
{
    if (ptr == NULL)
        return false;

#if LVGL_VERSION_MINOR >= 5
    return strncmp(ptr, suffix, len + 1) == 0;
#else
    return strncmp(ptr, suffix, len) == 0;
#endif
}

/* 9.5 gives every decoder a name and owns the draw buffer handlers; 9.1 has neither. */
static inline void lv_mpp_dec_set_decoder_name(lv_image_decoder_t *dec)
{
#if LVGL_VERSION_MINOR >= 5
    dec->name = "MPP";
#else
    LV_UNUSED(dec);
#endif
}

static inline void lv_mpp_dec_set_buf_handlers(lv_draw_buf_t *buf)
{
#if LVGL_VERSION_MINOR >= 5
    buf->handlers = lv_draw_buf_get_handlers();
#else
    LV_UNUSED(buf);
#endif
}

/* 9.5 dropped the per-decoder free callback and registers it on the global image
 * cache instead; that is also why the callback has to filter entries by decoder. */
static inline void lv_mpp_dec_set_cache_free_cb(lv_image_decoder_t *dec, lv_cache_free_cb_t cb)
{
#if LVGL_VERSION_MINOR >= 5
    lv_global_t *global = LV_GLOBAL_DEFAULT();

    if (global->img_cache)
        lv_cache_set_free_cb(global->img_cache, cb, NULL);
#else
    lv_image_decoder_set_cache_free_cb(dec, cb);
#endif
}

/* 9.5's lv_image_decoder_close() releases the cache entry itself; 9.1 leaves that to
 * the decoder's own close callback. */
static inline void lv_mpp_dec_release_cache_entry(lv_image_decoder_dsc_t *dsc)
{
#if LVGL_VERSION_MINOR >= 5
    LV_UNUSED(dsc);
#else
    lv_cache_release(dsc->cache, dsc->cache_entry, NULL);
#endif
}

static inline void lv_compat_obj_set_hidden(lv_obj_t *obj, bool en)
{
#if LVGL_VERSION_MINOR >= 6
    lv_obj_set_hidden(obj, en);
#else
    if (en)
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
#endif
}

#endif /*LVGL_COMPAT_H*/
