/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  ZeQuan Liang <zequan.liang@artinchip.com>
 */

#ifndef LV_ARTVG_STROKE_EXPAND_TVG_H
#define LV_ARTVG_STROKE_EXPAND_TVG_H

#include "lv_draw_artvg.h"

#if LV_USE_DRAW_ARTVG && LV_USE_DRAW_ARTVG_VECTOR && LV_USE_THORVG_INTERNAL

#include "src/libs/thorvg/tvgSwCommon.h"

bool lv_artvg_stroke_expand_shape(const tvg::RenderShape &rshape,
                                  const tvg::Matrix &transform,
                                  SwOutline &outline);

#endif
#endif
