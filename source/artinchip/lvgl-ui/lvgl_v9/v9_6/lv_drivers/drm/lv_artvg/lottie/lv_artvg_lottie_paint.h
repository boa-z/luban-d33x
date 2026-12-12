/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Turns ThorVG paints into ArtVG paths/gradients and answers the pure paint
 * questions the engine asks (region, opaque full-canvas rectangle).
 */

#ifndef LV_ARTVG_LOTTIE_PAINT_H
#define LV_ARTVG_LOTTIE_PAINT_H

#include "lv_draw_artvg.h"

#if LV_USE_DRAW_ARTVG_LOTTIE && LV_USE_THORVG_INTERNAL

#include "lv_artvg_lottie_types.h"

namespace artvg_lottie {

bool stroke_visible(const tvg::RenderShape & rshape, uint8_t opacity);

uint32_t collapse_gradient(artvg_gradient_t * grad);

inline artvg_gradient_t solid_gradient(uint32_t argb)
{
    artvg_gradient_t g = {};
    g.count = 1;
    g.colors[0] = argb;
    g.precision = ARTVG_GRADIENT_PRECISION_NONE;
    return g;
}

inline artvg_gradient_t white_gradient()
{
    return solid_gradient(0xFFFFFFFFu);
}

class PaintBuilder
{
public:
    explicit PaintBuilder(artvg_t * vg) : vg_(vg) {}

    bool build_gradient(ArtVgPaint * paint, const tvg::Fill * fill);

    bool build_path(ArtVgPaint * paint, const tvg::RenderShape & rshape);

    bool build_stroke(ArtVgTask * t);

    void release(ArtVgPaint * paint);

    tvg::RenderRegion region(const ArtVgTask * t, const ArtVgPaint & p,
                             int target_w, int target_h) const;

private:
    artvg_t * vg_;
};

}

#endif

#endif
