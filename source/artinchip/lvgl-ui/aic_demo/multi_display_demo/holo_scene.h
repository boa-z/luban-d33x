/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef HOLO_SCENE_H
#define HOLO_SCENE_H

#ifdef __cplusplus
extern "C" {
#endif

#include "lvgl.h"

lv_obj_t *holo_scene_create(lv_obj_t *parent);

void holo_scene_set_running(lv_obj_t *scene, bool running);
void holo_scene_set_period(lv_obj_t *scene, uint32_t period_ms);
void holo_scene_set_color(lv_obj_t *scene, uint32_t rgb);
void holo_scene_set_mode(lv_obj_t *scene, uint32_t mode);
void holo_scene_set_layers(lv_obj_t *scene, uint32_t layers);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* HOLO_SCENE_H */
