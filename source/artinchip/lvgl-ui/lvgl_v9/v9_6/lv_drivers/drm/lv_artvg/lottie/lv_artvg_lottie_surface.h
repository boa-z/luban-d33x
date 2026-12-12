/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * ArtVG offscreen surfaces used by the Lottie engine: the grow-only scratch
 * pool (gradient texture/mask, clip mask, clip content) and the cropped blit
 * used to blend a surface back into its destination.
 */

#ifndef LV_ARTVG_LOTTIE_SURFACE_H
#define LV_ARTVG_LOTTIE_SURFACE_H

#include "lv_draw_artvg.h"

#if LV_USE_DRAW_ARTVG_LOTTIE && LV_USE_THORVG_INTERNAL

#include "lv_artvg_lottie_support.h"

namespace artvg_lottie {

class SurfacePool
{
public:
    enum class Slot {
        GradTex,
        GradMask,
        ClipMask,
        ClipTexArgb,
        ClipTexA8,
        ClipGroupArgb,
        Count,
    };

    struct mpp_buf * acquire(artvg_t * vg, Slot slot, int w, int h,
                             enum mpp_pixel_format format);
    void release(artvg_t * vg);

private:
    struct Entry {
        struct mpp_buf * buf = nullptr;
        int w = 0;
        int h = 0;
    };
    Entry slots_[(int)Slot::Count];
};

bool blit_cropped(artvg_t * vg, struct mpp_buf * src, int sx, int sy, int w, int h,
                  struct mpp_buf * dst, int dx, int dy, struct mpp_buf * mask,
                  uint8_t alpha, uint8_t out_premul, artvg_alpha_blend_t rules,
                  int mask_sx = 0, int mask_sy = 0);

}

#endif

#endif
