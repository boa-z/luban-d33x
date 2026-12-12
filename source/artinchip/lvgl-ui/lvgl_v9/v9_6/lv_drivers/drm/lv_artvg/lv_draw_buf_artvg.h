/**
 * @file lv_artvg_dma_buf.h
 * @brief ArtVG DMA buffer management for LVGL
 *
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef LV_ARTVG_DMA_BUF_H
#define LV_ARTVG_DMA_BUF_H

#include "lv_draw_artvg.h"

#if LV_USE_DRAW_ARTVG_BUF_HANDLER

void lv_draw_buf_artvg_init_handlers(void);
void lv_draw_buf_artvg_deinit_handlers(void);

#endif /* LV_USE_DRAW_ARTVG_BUF_HANDLER */

#endif /* LV_ARTVG_DMA_BUF_H */
