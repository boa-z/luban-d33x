/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef LV_ARTVG_LOTTIE_COMPOSITOR_H
#define LV_ARTVG_LOTTIE_COMPOSITOR_H

#include "lv_draw_artvg.h"

#if LV_USE_DRAW_ARTVG_LOTTIE && LV_USE_THORVG_INTERNAL

#include <vector>

#include "src/libs/thorvg/tvgRender.h"

class ArtVgLottieCompositor
{
public:
    enum class Stage : uint8_t {
        Mask,
        Content,
        PassThrough,
    };

    int32_t offsetX() const { return stack_.empty() ? 0 : stack_.back()->active_abs_x; }
    int32_t offsetY() const { return stack_.empty() ? 0 : stack_.back()->active_abs_y; }
    int32_t surfaceWidth() const;
    int32_t surfaceHeight() const;
    bool surfaceIsA8() const { return stack_.empty() ? false : stack_.back()->active_a8; }
    bool active() const { return !stack_.empty(); }

    struct mpp_buf * surface() const { return stack_.empty() ? nullptr : stack_.back()->active_buf; }

    void setMainTarget(struct mpp_buf * target);
    void resetFrame();
    void release(artvg_t * vg);

    tvg::RenderCompositor * begin(artvg_t * vg, const tvg::RenderRegion & region,
                                  tvg::ColorSpace cs, const char ** reason);
    bool isOurs(const tvg::RenderCompositor * cmp) const;

    bool setMethod(artvg_t * vg, tvg::RenderCompositor * cmp, tvg::CompositeMethod method,
                   uint8_t opacity, const char ** reason);

    bool end(artvg_t * vg, tvg::RenderCompositor * cmp, const char ** reason);

    bool mainTargetRegion(const tvg::RenderCompositor * cmp, tvg::RenderRegion * region) const;

    void bindSwCompositor(tvg::RenderCompositor * cmp, tvg::RenderCompositor * sw_cmp);
    tvg::RenderCompositor * swCompositor(tvg::RenderCompositor * cmp) const;

private:
    static const int kMaxDepth = 16;
    static const int kMaxStack = 64;

    struct ParentView {
        struct mpp_buf * buf = nullptr;
        int w = 0, h = 0;
        int32_t abs_x = 0, abs_y = 0;
        bool a8 = false;
    };

    struct Frame : public tvg::RenderCompositor {
        Stage stage = Stage::Content;
        tvg::ColorSpace cs = tvg::ColorSpace::Unsupported;
        tvg::CompositeMethod method = tvg::CompositeMethod::None;
        ParentView parent;
        struct mpp_buf * mask_buf = nullptr;
        struct mpp_buf * content_buf = nullptr;
        struct mpp_buf * invert_buf = nullptr;
        struct mpp_buf * active_buf = nullptr;
        int w = 0, h = 0;
        int32_t x = 0, y = 0;
        int32_t active_abs_x = 0, active_abs_y = 0;
        int active_w = 0, active_h = 0;
        bool active_a8 = false;
        uint8_t opacity = 255;
        bool retired = false;
        bool invisible = false;
        int depth = 0;
        tvg::RenderCompositor * sw_cmp = nullptr;
    };

    struct Pool {
        struct mpp_buf * buf = nullptr;
        int w = 0, h = 0;
    };

    ParentView parentView() const;
    struct mpp_buf * acquire(artvg_t * vg, Pool * pool, int depth, int w, int h,
                             enum mpp_pixel_format format);
    bool blit(artvg_t * vg, struct mpp_buf * src, int sx, int sy, int w, int h,
              struct mpp_buf * dst, int dx, int dy, struct mpp_buf * mask,
              uint8_t alpha, uint8_t out_premul, artvg_alpha_blend_t rules);
    void useMaskSurface(Frame * f);
    void useContentSurface(Frame * f);
    void useParentSurface(Frame * f);

    struct mpp_buf * main_ = nullptr;
    std::vector<Frame *> stack_;
    std::vector<Frame *> live_;
    int visible_depth_ = 0;
    Pool argb_[kMaxDepth];
    Pool mask_[kMaxDepth];
    Pool a8_content_[kMaxDepth];
    Pool invert_[kMaxDepth];
};

#endif

#endif
