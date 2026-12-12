/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Data shared between the ArtVG Lottie engine modules. These are private
 * implementation types, not a public interface.
 */

#ifndef LV_ARTVG_LOTTIE_TYPES_H
#define LV_ARTVG_LOTTIE_TYPES_H

#include "lv_artvg_lottie_support.h"

#if LV_USE_DRAW_ARTVG_LOTTIE && LV_USE_THORVG_INTERNAL

#include <vector>

namespace artvg_lottie {

struct ArtVgPaint {
    artvg_path_t * path = nullptr;
    uint32_t version = 0;
    bool device_path = false;
    bool gradient = false;
    bool grad_translucent = false;
    artvg_gradient_t grad = {};
    float grad_x1 = 0.0f, grad_y1 = 0.0f, grad_x2 = 0.0f, grad_y2 = 0.0f;
    tvg::Matrix fill_transform = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    uint8_t alpha = 0;
    uint32_t rgb = 0;
    tvg::FillRule rule = tvg::FillRule::Winding;
    float bounds_x1 = 0.0f, bounds_y1 = 0.0f, bounds_x2 = 0.0f, bounds_y2 = 0.0f;
    bool has_bounds = false;
};

struct ArtVgTask {
    const tvg::RenderShape * rshape = nullptr;
    tvg::Matrix transform = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    uint8_t opacity = 0;
    uint8_t flags = 0;
    bool clipper = false;

    bool hw = false;
    bool stroke_first = false;
    ArtVgPaint fill;
    ArtVgPaint stroke;

    std::vector<ArtVgTask *> clip_tasks;
    tvg::RenderRegion vp_clip = {0, 0, 0, 0};
    bool vp_clipped = false;

    tvg::RenderData sw_data = nullptr;
    bool sw_rendered = false;
    uint32_t frame_stamp = 0;
    tvg::BlendMethod blend = tvg::BlendMethod::Normal;
};

}

#endif

#endif
