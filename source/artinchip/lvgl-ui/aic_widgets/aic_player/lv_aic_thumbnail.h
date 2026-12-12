/*
 * Copyright (c) 2026 ArtInChip Technology Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors: <che.jiang@artinchip.com>
 */

/**
 * @file lv_aic_thumbnail.h
 *
 * Single-thumbnail async loader for LVGL.
 */

#ifndef LV_AIC_THUMBNAIL_H
#define LV_AIC_THUMBNAIL_H

#ifdef __cplusplus
extern "C" {
#endif

/*********************
 *      INCLUDES
 *********************/
#include "lvgl.h"
#include "./player_backend/player_backend_map.h"

/**********************
 * GLOBAL PROTOTYPES
 **********************/
/** Synchronous load — blocks until thumbnail is decoded and set on img_obj */
void lv_aic_thumbnail_load_sync(lv_obj_t *img_obj, const char *path, int w, int h);

/** Check if thumbnail has been loaded (non-blocking, no thread wait) */
bool lv_aic_thumbnail_is_loaded(lv_obj_t *img_obj);

/** Check if thumbnail is currently loading in background */
bool lv_aic_thumbnail_is_loading(lv_obj_t *img_obj);

/** Force unload thumbnail (munmap + destroy decoder + clear image) */
void lv_aic_thumbnail_unload(lv_obj_t *img_obj);

#ifdef __cplusplus
} /*extern "C"*/
#endif

#endif /* LV_AIC_THUMBNAIL_H */
