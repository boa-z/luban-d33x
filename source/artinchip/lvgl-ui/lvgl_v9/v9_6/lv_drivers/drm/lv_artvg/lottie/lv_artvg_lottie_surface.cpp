/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "lv_artvg_lottie_surface.h"

#if LV_USE_DRAW_ARTVG_LOTTIE && LV_USE_THORVG_INTERNAL

namespace artvg_lottie {

struct mpp_buf * SurfacePool::acquire(artvg_t * vg, Slot slot, int w, int h,
                                      enum mpp_pixel_format format)
{
    if(!vg) return nullptr;
    Entry & e = slots_[(int)slot];
    if(e.buf && e.w >= w && e.h >= h) return e.buf;

    if(e.buf) {
        artvg_free(vg, e.buf);
        e.buf = nullptr;
        e.w = e.h = 0;
    }

    struct mpp_buf * buf = artvg_allocate(vg, w, h, format);
    if(!buf) return nullptr;
    buf->flags = 0;
    e.buf = buf;
    e.w = w;
    e.h = h;
    return buf;
}

void SurfacePool::release(artvg_t * vg)
{
    for(auto & e : slots_) {
        if(e.buf && vg) artvg_free(vg, e.buf);
        e.buf = nullptr;
        e.w = e.h = 0;
    }
}

bool blit_cropped(artvg_t * vg, struct mpp_buf * src, int sx, int sy, int w, int h,
                  struct mpp_buf * dst, int dx, int dy, struct mpp_buf * mask,
                  uint8_t alpha, uint8_t out_premul, artvg_alpha_blend_t rules,
                  int mask_sx, int mask_sy)
{
    struct mpp_buf s = *src;
    s.crop_en = 1;
    s.crop.x = sx;
    s.crop.y = sy;
    s.crop.width = w;
    s.crop.height = h;

    struct mpp_buf d = *dst;
    d.crop_en = 1;
    d.crop.x = dx;
    d.crop.y = dy;
    d.crop.width = w;
    d.crop.height = h;

    struct mpp_buf m = {};
    if(mask) {
        m = *mask;
        m.crop_en = 1;
        m.crop.x = mask_sx;
        m.crop.y = mask_sy;
        m.crop.width = w;
        m.crop.height = h;
    }

    artvg_ctrl_t ctrl = {};
    ctrl.src_alpha_mode = ARTVG_ALPHA_MIXED;
    ctrl.src_global_alpha = alpha;
    ctrl.blend_output_premul = out_premul;
    ctrl.alpha_en = 1;
    ctrl.alpha_rules = rules;

    artvg_blit_ctl_t blit = {};
    blit.rotate = ARTVG_ROTATE_0;
    blit.mirror = ARTVG_MIRROR_NONE;

    return artvg_blit(vg, &s, &d, mask ? &m : nullptr, &ctrl, &blit) == ARTVG_SUCCESS;
}

} /* namespace artvg_lottie */

#endif /* LV_USE_DRAW_ARTVG_LOTTIE && LV_USE_THORVG_INTERNAL */
