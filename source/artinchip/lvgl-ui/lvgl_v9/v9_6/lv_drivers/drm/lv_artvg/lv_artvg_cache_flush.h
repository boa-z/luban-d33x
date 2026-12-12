/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef LV_ARTVG_CACHE_FLUSH_H
#define LV_ARTVG_CACHE_FLUSH_H

#include "lv_draw_buf_artvg.h"

#if LV_USE_DRAW_ARTVG_PARTIAL_FLUSH

void lv_artvg_flush_task_area(const lv_draw_task_t * t);

#endif /* LV_USE_DRAW_ARTVG_PARTIAL_FLUSH */

#endif /* LV_ARTVG_CACHE_FLUSH_H */
