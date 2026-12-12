/*
 * Copyright (C) 2022-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef AIC_UI_H
#define AIC_UI_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LVGL_PATH_ORI "/usr/local/share/lvgl_data/"
#define CONN(x, y) x#y
#define LVGL_PATH(y) CONN(LVGL_DIR, y)
#define LVGL_FONT_PATH(y) CONN(LVGL_PATH_ORI"font/", y)
#define LVGL_IMAGE_PATH(y) CONN(LVGL_DIR"image/", y)
#define LVGL_VIDEO_PATH(y) CONN(LVGL_DIR"video/", y)
#define FILE_LIST_PATH  "/usr/local/share/lvgl_data/"
#define LVGL_FILE_LIST_PATH(y) CONN(FILE_LIST_PATH, y)

#define LV_USE_AIC_SIMULATOR 0

/* use fake image to fill color */
#define FAKE_IMAGE_DECLARE(name) char fake_##name[256];

/* 9.5 opens the image file before it asks the decoders, so the name needs a real
 * (empty) file behind it; 9.1/v8 never open it and keep the original prefix. */
#ifndef FAKE_IMAGE_DIR
#if LVGL_VERSION_MINOR >= 5
#define FAKE_IMAGE_DIR "L:/tmp/"
#else
#define FAKE_IMAGE_DIR "L:/"
#endif
#endif

#if LVGL_VERSION_MINOR >= 5
void fake_image_ref(const char *name);
void fake_image_unref(const char *name);
#define FAKE_IMAGE_SET(name, size, w, h, blend, color) \
                do { \
                    snprintf(name, size, FAKE_IMAGE_DIR "%dx%d_%d_%08x.fake", \
                             w, h, blend, color); \
                    fake_image_ref(name); \
                } while (0)
#define FAKE_IMAGE_UNREF(name) fake_image_unref(name)
#else
#define FAKE_IMAGE_SET(name, size, w, h, blend, color) \
                snprintf(name, size, FAKE_IMAGE_DIR "%dx%d_%d_%08x.fake", \
                         w, h, blend, color)
#define FAKE_IMAGE_UNREF(name) ((void)0)
#endif

#define FAKE_IMAGE_INIT(name, w, h, blend, color) \
                FAKE_IMAGE_SET(fake_##name, sizeof(fake_##name), w, h, blend, color)
#define FAKE_IMAGE_NAME(name) (fake_##name)

#define FAKE_IMAGE_PARSE(fake_name, pwidth, pheight, pblend, pcolor) \
        fake_image_parse(fake_name, pwidth, pheight, pblend, pcolor)

static inline void fake_image_parse(char *fake_name, int *width,
                                    int *height, int *blend,
                                    unsigned int *color)
{
    char *cur_ptr;
    char *pos_ptr;
    char *base;
    int w, h, b;

    base = strrchr(fake_name, '/');
    cur_ptr = base ? base + 1 : fake_name;
    w = strtol(cur_ptr, &pos_ptr, 10);
    cur_ptr = pos_ptr + 1;
    h = strtol(cur_ptr, &pos_ptr, 10);
    cur_ptr = pos_ptr + 1;
    b = strtol(cur_ptr, &pos_ptr, 10);
    cur_ptr = pos_ptr + 1;

    if (width)  *width = w;
    if (height) *height = h;
    if (blend)  *blend = b;
    if (color)  *color = strtoul(cur_ptr, NULL, 16);
    return;
}

#define ui_snprintf(fmt, arg...) snprintf(fmt, 255, ##arg)

uint32_t custom_tick_get(void);

#ifdef __cplusplus
} /*extern "C"*/
#endif

#endif //AIC_UI_H
