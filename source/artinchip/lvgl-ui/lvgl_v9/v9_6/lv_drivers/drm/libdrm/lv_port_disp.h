/*
 * Copyright (C) 2025-2026, ArtInChip Technology Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Huahui Mai <huahui.mai@artinchip.com>
 */

#ifndef LV_PORT_DISP_H
#define LV_PORT_DISP_H

#ifdef __cplusplus
extern "C" {
#endif

#include "../lv_disp_types.h"

#ifndef DISP_SHOW_FPS
#define DISP_SHOW_FPS 1
#endif

void lv_port_disp_init(void);
void lv_img_cache_set_size(uint16_t max_num);
int fbdev_draw_fps(void);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /*LV_PORT_DISP_H*/
