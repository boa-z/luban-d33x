/*
 * Copyright (c) 2026 ArtInChip Technology Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: <che.jiang@artinchip.com>
 */

/**
 * @file lv_aic_thumbnail.c
 *
 * Single-thumbnail loader.  Decoding is synchronous; the widget only keeps
 * the mmap()ed RGB565 frame, everything else is released before returning.
 */

/*********************
 *      INCLUDES
 *********************/
#include "lv_aic_thumbnail.h"
#include "aic_thumbnail.h"
#include "dma_allocator.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define PATH_MAX_LEN 1024

/**********************
 *      TYPEDEFS
 **********************/
struct async_load_ctx {
    lv_obj_t *img_obj;
    struct aic_thumbnail *t;
    void *vaddr;
    int size;
    lv_image_dsc_t dsc;
    char path[PATH_MAX_LEN];
    int w, h;
    bool done;
    bool loading;
};

/**********************
 *  STATIC PROTOTYPES
 **********************/
static void thumb_delete_cb(lv_event_t *e);

/**********************
 *   STATIC FUNCTIONS
 **********************/

static void cleanup_ctx(struct async_load_ctx *ctx)
{
    if (ctx->vaddr) {
        munmap(ctx->vaddr, ctx->size);
        ctx->vaddr = NULL;
    }
    if (ctx->t) {
        aic_thumbnail_destroy(ctx->t);
        ctx->t = NULL;
    }
    free(ctx);
}

static void thumb_delete_cb(lv_event_t *e)
{
    struct async_load_ctx *ctx = lv_event_get_user_data(e);
    if (!ctx)
        return;
    ctx->img_obj = NULL; /* the widget is going away, nothing can use it */
    cleanup_ctx(ctx);
}

void lv_aic_thumbnail_load_sync(lv_obj_t *img_obj, const char *path, int w, int h)
{
    struct async_load_ctx *ctx;
    struct aic_thumbnail_frame_info info;
    struct mpp_frame *frame;
    int size;

    if (!img_obj || !path)
        return;

    /* a previous load on this object must not leave a second ctx behind */
    lv_aic_thumbnail_unload(img_obj);

    ctx = calloc(1, sizeof(*ctx));
    if (!ctx)
        return;
    ctx->img_obj = img_obj;
    ctx->loading = true;
    lv_obj_add_event_cb(img_obj, thumb_delete_cb, LV_EVENT_DELETE, ctx);

    ctx->t = aic_thumbnail_create();
    if (!ctx->t)
        goto fail;
    if (aic_thumbnail_set_url(ctx->t, path))
        goto fail;

    memset(&info, 0, sizeof(info));
    info.time_us = 0;
    info.width = w;
    info.height = h;
    info.format = MPP_FMT_RGB_565;

    frame = aic_thumbnail_get_frame(ctx->t, &info);
    if (!frame)
        goto fail;

    size = frame->buf.stride[0] * frame->buf.size.height;
    ctx->vaddr = dmabuf_mmap(frame->buf.fd[0], size);
    if (!ctx->vaddr)
        goto fail;
    dmabuf_sync(frame->buf.fd[0], CACHE_INVALID);
    ctx->size = size;
    ctx->dsc.header.w = frame->buf.size.width;
    ctx->dsc.header.h = frame->buf.size.height;
    ctx->dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    ctx->dsc.header.stride = frame->buf.size.width * 2;
    ctx->dsc.data_size = size;
    ctx->dsc.data = ctx->vaddr;

    lv_image_set_src(img_obj, &ctx->dsc);

    aic_thumbnail_destroy(ctx->t);
    ctx->t = NULL;

    ctx->done = true;
    ctx->loading = false;
    return;

fail:
    lv_obj_remove_event_cb_with_user_data(img_obj, thumb_delete_cb, ctx);
    cleanup_ctx(ctx);
}

static struct async_load_ctx *find_ctx(lv_obj_t *img_obj)
{
    int cnt = lv_obj_get_event_count(img_obj);
    for (int i = 0; i < cnt; i++) {
        lv_event_dsc_t *dsc = lv_obj_get_event_dsc(img_obj, i);
        if (dsc && dsc->cb == (lv_event_cb_t)thumb_delete_cb)
            return (struct async_load_ctx *)dsc->user_data;
    }
    return NULL;
}
bool lv_aic_thumbnail_is_loaded(lv_obj_t *img_obj)
{

    if (!img_obj)
        return false;
    struct async_load_ctx *ctx = find_ctx(img_obj);
    return ctx && ctx->done;
}

bool lv_aic_thumbnail_is_loading(lv_obj_t *img_obj)
{
    if (!img_obj)
        return false;
    struct async_load_ctx *ctx = find_ctx(img_obj);
    return ctx && ctx->loading;
}

void lv_aic_thumbnail_unload(lv_obj_t *img_obj)
{
    struct async_load_ctx *ctx;

    if (!img_obj)
        return;

    lv_image_set_src(img_obj, NULL);

    /* release every ctx attached to this object, not just the first one */
    while ((ctx = find_ctx(img_obj)) != NULL) {
        lv_obj_remove_event_cb_with_user_data(img_obj, thumb_delete_cb, ctx);
        ctx->img_obj = NULL;
        cleanup_ctx(ctx);
    }
}
