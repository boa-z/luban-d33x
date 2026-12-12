/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "lv_artvg_lottie_compositor.h"
#include "lv_artvg_lottie_surface.h"

#if LV_USE_DRAW_ARTVG_LOTTIE && LV_USE_THORVG_INTERNAL

using namespace tvg;

bool ArtVgLottieCompositor::blit(artvg_t * vg, struct mpp_buf * src, int sx, int sy, int w,
                                 int h, struct mpp_buf * dst, int dx, int dy,
                                 struct mpp_buf * mask, uint8_t alpha, uint8_t out_premul,
                                 artvg_alpha_blend_t rules)
{
    if(!artvg_lottie::blit_cropped(vg, src, sx, sy, w, h, dst, dx, dy, mask, alpha,
                                   out_premul, rules)) return false;
    return true;
}

void ArtVgLottieCompositor::setMainTarget(struct mpp_buf * target)
{
    main_ = target;
}

void ArtVgLottieCompositor::resetFrame()
{
    for(Frame * f : live_) delete f;
    live_.clear();
    stack_.clear();
    visible_depth_ = 0;
}

void ArtVgLottieCompositor::release(artvg_t * vg)
{
    resetFrame();
    Pool * pools[] = {
        argb_, mask_, a8_content_, invert_,
    };
    for(Pool * pool : pools) {
        for(int i = 0; i < kMaxDepth; i++) {
            if(pool[i].buf) {
                if(vg) artvg_free(vg, pool[i].buf);
                pool[i].buf = nullptr;
                pool[i].w = pool[i].h = 0;
            }
        }
    }
}

struct mpp_buf * ArtVgLottieCompositor::acquire(artvg_t * vg, Pool * pool, int depth, int w, int h,
                                                enum mpp_pixel_format format)
{
    Pool & p = pool[depth];
    if(p.buf && p.w >= w && p.h >= h) return p.buf;

    if(p.buf) {
        artvg_free(vg, p.buf);
        p.buf = nullptr;
        p.w = p.h = 0;
    }

    struct mpp_buf * buf = artvg_allocate(vg, w, h, format);
    if(!buf) return nullptr;
    buf->flags = 0;
    p.buf = buf;
    p.w = w;
    p.h = h;
    return buf;
}

ArtVgLottieCompositor::ParentView ArtVgLottieCompositor::parentView() const
{
    ParentView pv;
    if(stack_.empty()) {
        if(main_) {
            pv.buf = main_;
            pv.w = (int)main_->size.width;
            pv.h = (int)main_->size.height;
            pv.abs_x = 0;
            pv.abs_y = 0;
            pv.a8 = false;
        }
        return pv;
    }

    const Frame * f = stack_.back();
    pv.buf = f->active_buf;
    pv.w = f->active_w;
    pv.h = f->active_h;
    pv.abs_x = f->active_abs_x;
    pv.abs_y = f->active_abs_y;
    pv.a8 = f->active_a8;
    return pv;
}

int32_t ArtVgLottieCompositor::surfaceWidth() const
{
    return stack_.empty() ? 0 : stack_.back()->active_w;
}

int32_t ArtVgLottieCompositor::surfaceHeight() const
{
    return stack_.empty() ? 0 : stack_.back()->active_h;
}

void ArtVgLottieCompositor::useMaskSurface(Frame * f)
{
    f->stage = Stage::Mask;
    f->active_buf = f->mask_buf;
    f->active_w = f->w;
    f->active_h = f->h;
    f->active_abs_x = f->parent.abs_x + f->x;
    f->active_abs_y = f->parent.abs_y + f->y;
    f->active_a8 = true;
}

void ArtVgLottieCompositor::useContentSurface(Frame * f)
{
    f->stage = Stage::Content;
    f->active_buf = f->content_buf;
    f->active_w = f->w;
    f->active_h = f->h;
    f->active_abs_x = f->parent.abs_x + f->x;
    f->active_abs_y = f->parent.abs_y + f->y;
    f->active_a8 = f->content_buf->format == MPP_FMT_A8;
}

void ArtVgLottieCompositor::useParentSurface(Frame * f)
{
    f->stage = Stage::PassThrough;
    f->active_buf = f->parent.buf;
    f->active_w = f->parent.w;
    f->active_h = f->parent.h;
    f->active_abs_x = f->parent.abs_x;
    f->active_abs_y = f->parent.abs_y;
    f->active_a8 = f->parent.a8;
}

RenderCompositor * ArtVgLottieCompositor::begin(artvg_t * vg, const RenderRegion & region,
                                                ColorSpace cs, const char ** reason)
{
    if(!vg || !main_) {
        *reason = "composite";
        return nullptr;
    }
    if(cs != ColorSpace::ARGB8888 && cs != ColorSpace::Grayscale8) {
        *reason = "composite-colorspace";
        return nullptr;
    }
    if(visible_depth_ >= kMaxDepth || (int)stack_.size() >= kMaxStack) {
        artvg_lottie::log("composite-depth depth=%d stack=%d region=%d,%d %dx%d",
                          visible_depth_, (int)stack_.size(), region.x, region.y, region.w,
                          region.h);
        *reason = "composite-depth";
        return nullptr;
    }

    ParentView parent = parentView();

    auto invisibleFrame = [&]() -> RenderCompositor * {
        Frame * f = new Frame;
        f->cs = cs;
        f->parent = parent;
        f->invisible = true;
        stack_.push_back(f);
        live_.push_back(f);
        return f;
    };
    if(!stack_.empty() && stack_.back()->invisible) return invisibleFrame();
    if(!parent.buf || parent.w <= 0 || parent.h <= 0) {
        *reason = "composite";
        return nullptr;
    }

    int x0 = region.x - parent.abs_x - 1;
    int y0 = region.y - parent.abs_y - 1;
    int x1 = region.x - parent.abs_x + region.w + 1;
    int y1 = region.y - parent.abs_y + region.h + 1;
    if(x0 < 0) x0 = 0;
    if(y0 < 0) y0 = 0;
    if(x1 > parent.w) x1 = parent.w;
    if(y1 > parent.h) y1 = parent.h;
    if(x1 <= x0 || y1 <= y0) return invisibleFrame();

    int w = x1 - x0;
    int h = y1 - y0;

    Frame * f = new Frame;
    f->depth = visible_depth_++;
    f->cs = cs;
    f->parent = parent;
    f->w = w;
    f->h = h;
    f->x = x0;
    f->y = y0;

    if(cs == ColorSpace::Grayscale8) {
        f->mask_buf = acquire(vg, mask_, f->depth, w, h, MPP_FMT_A8);
        if(!f->mask_buf) {
            visible_depth_--;
            delete f;
            *reason = "composite-alloc";
            return nullptr;
        }
        if(artvg_clear(vg, f->mask_buf, 0) != ARTVG_SUCCESS) {
            visible_depth_--;
            delete f;
            *reason = "composite-clear";
            return nullptr;
        }
        useMaskSurface(f);
    }
    else if(parent.a8) {
        f->content_buf = acquire(vg, a8_content_, f->depth, w, h, MPP_FMT_A8);
        if(!f->content_buf) {
            visible_depth_--;
            delete f;
            *reason = "composite-alloc";
            return nullptr;
        }
        if(artvg_clear(vg, f->content_buf, 0) != ARTVG_SUCCESS) {
            visible_depth_--;
            delete f;
            *reason = "composite-clear";
            return nullptr;
        }
        useContentSurface(f);
    }
    else {
        f->content_buf = acquire(vg, argb_, f->depth, w, h, MPP_FMT_ARGB_8888);
        if(!f->content_buf) {
            visible_depth_--;
            delete f;
            *reason = "composite-alloc";
            return nullptr;
        }
        if(artvg_clear(vg, f->content_buf, 0) != ARTVG_SUCCESS) {
            visible_depth_--;
            delete f;
            *reason = "composite-clear";
            return nullptr;
        }
        useContentSurface(f);
    }

    f->opacity = 255;
    f->method = CompositeMethod::None;
    f->retired = false;
    stack_.push_back(f);
    live_.push_back(f);
    return f;
}

bool ArtVgLottieCompositor::isOurs(const RenderCompositor * cmp) const
{
    if(!cmp) return false;
    for(const Frame * f : live_) {
        if(static_cast<const RenderCompositor *>(f) == cmp) return true;
    }
    return false;
}

bool ArtVgLottieCompositor::setMethod(artvg_t * vg, RenderCompositor * cmp, CompositeMethod method,
                                      uint8_t opacity, const char ** reason)
{
    Frame * f = static_cast<Frame *>(cmp);
    if(f->retired) return false;
    if(f->invisible) {
        f->method = method;
        return true;
    }
    if(method == CompositeMethod::None) {
        if(f->cs == ColorSpace::Grayscale8) {
            return true;
        }
        f->opacity = opacity;
        return true;
    }

    if(f->cs != ColorSpace::Grayscale8 || !f->mask_buf) {
        *reason = "composite-method";
        return false;
    }

    if(method == CompositeMethod::AlphaMask || method == CompositeMethod::InvAlphaMask) {
        if(!f->content_buf) {
            f->content_buf = f->parent.a8 ?
                             acquire(vg, a8_content_, f->depth, f->w, f->h, MPP_FMT_A8) :
                             acquire(vg, argb_, f->depth, f->w, f->h, MPP_FMT_ARGB_8888);
            if(!f->content_buf) {
                *reason = "composite-alloc";
                return false;
            }
        }
        if(artvg_clear(vg, f->content_buf, 0) != ARTVG_SUCCESS) {
            *reason = "composite-clear";
            return false;
        }
        f->method = method;
        useContentSurface(f);
        return true;
    }

    if(method == CompositeMethod::AddMask ||
       method == CompositeMethod::SubtractMask ||
       method == CompositeMethod::IntersectMask) {
        if(!f->parent.a8 || !f->parent.buf) {
            *reason = "composite-method";
            return false;
        }
        if(method == CompositeMethod::AddMask) {
            if(!blit(vg, f->mask_buf, 0, 0, f->w, f->h, f->parent.buf, f->x, f->y, nullptr,
                        255, 0, ARTVG_BLEND_SRC_OVER)) {
                *reason = "composite-blit";
                return false;
            }
        }
        f->method = method;
        useParentSurface(f);
        return true;
    }

    *reason = (method == CompositeMethod::LumaMask || method == CompositeMethod::InvLumaMask) ?
              "luma-matte" : "composite-method";
    return false;
}

bool ArtVgLottieCompositor::end(artvg_t * vg, RenderCompositor * cmp, const char ** reason)
{
    Frame * f = static_cast<Frame *>(cmp);
    if(f->retired) return true;
    if(stack_.empty() || stack_.back() != f) {
        *reason = "composite-order";
        return false;
    }

    stack_.pop_back();

    if(f->invisible) {
        f->retired = true;
        return true;
    }
    visible_depth_--;

    bool ok = true;
    if(f->stage == Stage::PassThrough) {
        if(f->method == CompositeMethod::SubtractMask ||
           f->method == CompositeMethod::IntersectMask) {
            artvg_alpha_blend_t blend = (f->method == CompositeMethod::SubtractMask) ?
                                        ARTVG_BLEND_DST_OUT : ARTVG_BLEND_DST_IN;
            ok = blit(vg, f->mask_buf, 0, 0, f->w, f->h, f->parent.buf, f->x, f->y,
                      nullptr, 255, 0, blend);
        }
    }
    else {
        if(f->method == CompositeMethod::None) {
            if(f->opacity > 0) {
                uint8_t out_premul = stack_.empty() ? 1 : 0;
                ok = blit(vg, f->active_buf, 0, 0, f->w, f->h, f->parent.buf,
                             f->x, f->y, nullptr, f->opacity, out_premul,
                             ARTVG_BLEND_SRC_OVER);
            }
        }
        else {
            struct mpp_buf * mask = f->mask_buf;
            if(f->method == CompositeMethod::InvAlphaMask) {
                f->invert_buf = acquire(vg, invert_, f->depth, f->w, f->h, MPP_FMT_A8);
                if(!f->invert_buf) {
                    *reason = "composite-alloc";
                    return false;
                }
                if(artvg_clear(vg, f->invert_buf, 0xFFFFFFFFu) != ARTVG_SUCCESS) {
                    *reason = "composite-clear";
                    return false;
                }
                if(!blit(vg, f->mask_buf, 0, 0, f->w, f->h, f->invert_buf, 0, 0,
                            nullptr, 255, 0, ARTVG_BLEND_DST_OUT)) {
                    *reason = "composite-blit";
                    return false;
                }
                mask = f->invert_buf;
            }
            if(ok) {
                uint8_t out_premul = stack_.empty() ? 1 : 0;
                ok = blit(vg, f->active_buf, 0, 0, f->w, f->h, f->parent.buf,
                             f->x, f->y, mask, 255, out_premul, ARTVG_BLEND_SRC_OVER);
            }
        }
    }

    f->retired = true;
    if(!ok) *reason = "composite-blit";
    return ok;
}

bool ArtVgLottieCompositor::mainTargetRegion(const RenderCompositor * cmp,
                                             RenderRegion * region) const
{
    if(!cmp || !region || !main_) return false;
    const Frame * f = static_cast<const Frame *>(cmp);
    if(f->depth != 0 || f->invisible) return false;
    region->x = f->x;
    region->y = f->y;
    region->w = f->w;
    region->h = f->h;
    return true;
}

void ArtVgLottieCompositor::bindSwCompositor(RenderCompositor * cmp, RenderCompositor * sw_cmp)
{
    if(cmp && isOurs(cmp)) static_cast<Frame *>(cmp)->sw_cmp = sw_cmp;
}

RenderCompositor * ArtVgLottieCompositor::swCompositor(RenderCompositor * cmp) const
{
    return (cmp && isOurs(cmp)) ? static_cast<const Frame *>(cmp)->sw_cmp : nullptr;
}

#endif
