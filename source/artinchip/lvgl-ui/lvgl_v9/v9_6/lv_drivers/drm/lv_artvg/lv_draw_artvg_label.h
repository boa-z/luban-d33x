/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  ZeQuan Liang <zequan.liang@artinchip.com>
 */

#ifndef LV_DRAW_ARTVG_LABEL_H
#define LV_DRAW_ARTVG_LABEL_H

#ifdef __cplusplus
extern "C" {
#endif

#include "lv_draw_artvg.h"

#if LV_USE_DRAW_ARTVG
#if LV_USE_DRAW_ARTVG_LABEL

/* Forward declaration to avoid circular include dependency */
typedef struct _lv_draw_artvg_unit_t lv_draw_artvg_unit_t;

void lv_draw_artvg_label_init(lv_draw_artvg_unit_t * u);

void lv_draw_artvg_label(lv_draw_task_t * t, const lv_draw_label_dsc_t * dsc,
                         const lv_area_t * coords);

void lv_draw_artvg_letter(lv_draw_task_t * t, const lv_draw_letter_dsc_t * dsc,
                          const lv_area_t * coords);

#endif /* LV_USE_DRAW_ARTVG_LABEL */
#endif /* LV_USE_DRAW_ARTVG */

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* LV_DRAW_ARTVG_LABEL_H */
