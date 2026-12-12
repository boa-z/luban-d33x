/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "lv_draw_artvg.h"

#if LV_USE_DRAW_ARTVG_LOTTIE && LV_USE_THORVG_INTERNAL

#include "lv_artvg_lottie_engine.h"
#include "lv_artvg_lottie_compositor.h"
#include "lv_artvg_lottie_paint.h"
#include "lv_artvg_lottie_support.h"
#include "lv_artvg_lottie_surface.h"
#include "lv_artvg_lottie_types.h"

#include <cfloat>
#include <climits>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "dma_allocator.h"

#include "src/libs/thorvg/thorvg_capi.h"
#include "src/libs/thorvg/tvgEngineFactory.h"
#include "src/libs/thorvg/tvgFill.h"
#include "src/libs/thorvg/tvgMath.h"
#include "src/libs/thorvg/tvgSwRenderer.h"

using namespace tvg;

using artvg_lottie::ArtVgPaint;
using artvg_lottie::ArtVgTask;

namespace {

using artvg_lottie::env_on;
using artvg_lottie::mul_opacity;
using artvg_lottie::prof_now_us;
using artvg_lottie::rect_shape;
using artvg_lottie::stroke_visible;
using artvg_lottie::transform_point;

uint64_t clip_geometry_hash(const tvg::RenderShape & rshape, const tvg::Matrix & m,
                            tvg::FillRule rule)
{
    uint64_t h = 1469598103934665603ull;
    auto mix = [&h](uint64_t v) {
        h ^= v;
        h *= 1099511628211ull;
    };
    mix(rshape.path.cmds.count);
    mix(rshape.path.pts.count);
    mix((uint64_t)rule);
    for(uint32_t i = 0; i < rshape.path.cmds.count; i++) mix((uint64_t)rshape.path.cmds[i]);
    for(uint32_t i = 0; i < rshape.path.pts.count; i++) {
        uint32_t x, y;
        memcpy(&x, &rshape.path.pts[i].x, sizeof(x));
        memcpy(&y, &rshape.path.pts[i].y, sizeof(y));
        mix(x);
        mix(y);
    }
    const float v[9] = { m.e11, m.e12, m.e13, m.e21, m.e22, m.e23, m.e31, m.e32, m.e33 };
    for(int i = 0; i < 9; i++) {
        uint32_t u;
        memcpy(&u, &v[i], sizeof(u));
        mix(u);
    }
    return h;
}

constexpr uint32_t SOURCE_FEATURE_IMAGE_LAYER = 1u << 0;
constexpr uint32_t SOURCE_FEATURE_TEXT_LAYER = 1u << 1;

struct HwOp {
    enum Kind : uint8_t { Shape, Target, Begin, End } kind = Shape;
    ArtVgTask * task = nullptr;
    RenderCompositor * cmp = nullptr;
    RenderRegion region = {0, 0, 0, 0};
    ColorSpace cs = ColorSpace::Unsupported;
    CompositeMethod method = CompositeMethod::None;
    uint8_t opacity = 255;
};

struct PoisonEntry {
    char name[160];
    char reason[24];
    bool logged;
};
PoisonEntry g_poison[8];
int g_poison_count = 0;

void poisonAsset(const char * asset, const char * reason)
{
    if(!asset || !asset[0]) return;
    for(int i = 0; i < g_poison_count; i++) {
        if(strcmp(g_poison[i].name, asset) == 0) return;
    }
    if(g_poison_count >= (int)(sizeof(g_poison) / sizeof(g_poison[0]))) return;

    PoisonEntry & p = g_poison[g_poison_count++];
    strncpy(p.name, asset, sizeof(p.name) - 1);
    p.name[sizeof(p.name) - 1] = '\0';
    strncpy(p.reason, reason ? reason : "", sizeof(p.reason) - 1);
    p.reason[sizeof(p.reason) - 1] = '\0';
    p.logged = false;
    artvg_lottie::log("poison=add asset=%s reason=hw-error op=%s", p.name, p.reason);
}

bool poisonHit(const char * asset)
{
    if(!asset || !asset[0]) return false;
    for(int i = 0; i < g_poison_count; i++) {
        if(strcmp(g_poison[i].name, asset) != 0) continue;
        if(!g_poison[i].logged) {
            g_poison[i].logged = true;
            artvg_lottie::log("poison=hit asset=%s reason=%s mode=cpu", asset,
                              g_poison[i].reason);
        }
        return true;
    }
    return false;
}

}

class ArtVgLottieRenderer : public RenderMethod
{
public:
    ArtVgLottieRenderer();
    ~ArtVgLottieRenderer() override;

    bool valid() const { return sw_ != nullptr; }

    RenderData prepare(const RenderShape & rshape, RenderData data, const Matrix & transform,
                       Array<RenderData> & clips, uint8_t opacity, RenderUpdateFlag flags,
                       bool clipper) override;
    RenderData prepare(RenderSurface * surface, RenderData data, const Matrix & transform,
                       Array<RenderData> & clips, uint8_t opacity, RenderUpdateFlag flags) override;

    bool preRender() override;
    bool renderShape(RenderData data) override;
    bool renderImage(RenderData data) override;
    bool postRender() override;
    void dispose(RenderData data) override;

    RenderRegion region(RenderData data) override;
    RenderRegion viewport() override;
    bool viewport(const RenderRegion & vp) override;
    bool blend(BlendMethod method) override;
    ColorSpace colorSpace() override;
    const RenderSurface * mainSurface() override;

    bool clear() override;
    bool sync() override;
    bool target(pixel_t * data, uint32_t stride, uint32_t w, uint32_t h, ColorSpace cs,
                int dma_fd) override;

    RenderCompositor * target(const RenderRegion & region, ColorSpace cs) override;
    bool beginComposite(RenderCompositor * cmp, CompositeMethod method, uint8_t opacity) override;
    bool endComposite(RenderCompositor * cmp) override;

    bool prepare(RenderEffect * effect) override;
    bool effect(RenderCompositor * cmp, const RenderEffect * effect) override;

    void engineLabel(const char * label) override;
    void sourceFeatures(uint32_t features) override;

private:
    bool hwActive() const
    {
        return hw_target_ && !cpu_only_ && !fallback_.active() && !forced_cpu_ &&
               vg_ != nullptr;
    }
    bool selectHwTarget(int dma_fd);
    void releaseHwTarget();
    void closeHwContext();
    bool assetInCpuList(const char * asset) const;
    void resetTargetState();
    void clearTargetCpu();
    void fallbackAsset(const char * reason);
    void fallbackToCpuFrame(const char * reason);
    void handleHwFailure(const char * op);
    void logFrameSummary();
    const char * assetLabel() const { return asset_name_[0] ? asset_name_ : "<none>"; }
    void invalidateTarget();
    void flushDirty();
    void addDirtyRegion(const RenderRegion & r);
    void addDirtyRect(int x1, int y1, int x2, int y2);

    ArtVgTask * getTask(RenderData data) { return static_cast<ArtVgTask *>(data); }
    ArtVgTask * newTask(RenderData data);
    void forgetTask(ArtVgTask * t);
    void freePaths(ArtVgTask * t);
    bool cropPaintTarget(const ArtVgTask * t, const ArtVgPaint & p, struct mpp_buf * dst,
                         int tx, int ty, int tw, int th);
    bool clipsContained(const ArtVgTask * t, Array<RenderData> & clips);
    bool resolveClips(ArtVgTask * t, Array<RenderData> & clips);
    RenderData prepareSwCurrent(ArtVgTask * t, Array<RenderData> & clips, uint8_t opacity,
                                RenderUpdateFlag flags, bool clipper);
    RenderData prepareSwTask(ArtVgTask * t, uint8_t opacity, RenderUpdateFlag flags,
                             bool clipper);
    bool ensureSwData(ArtVgTask * t);
    void convertPreparedToSw();
    void markPrepared(ArtVgTask * t);
    void markRendered(ArtVgTask * t);
    bool renderPaintsHw(ArtVgTask * t);
    bool renderShapeWithClips(ArtVgTask * t);
    bool clipGroupAppend(ArtVgTask * t, struct mpp_buf * target, struct mpp_buf * mask,
                         int tx, int ty, int tw, int th,
                         const artvg_lottie::CropBox & box);
    bool flushClipGroup();
    void resetClipGroup();
    bool foldRectClips(const ArtVgTask * t);
    bool clampRectClip(artvg_lottie::CropBox * box, int tx, int ty) const;
    bool buildClipMask(ArtVgTask * t, int ox, int oy, int w, int h, struct mpp_buf ** mask_out);
    bool clipMaskMatches(const ArtVgTask * t, int ox, int oy, int w, int h) const;
    void rememberClipMask(const ArtVgTask * t, int ox, int oy, int w, int h);
    void invalidateClipMask();
    bool renderPaintHw(ArtVgTask * t, const ArtVgPaint & p, struct mpp_buf * target,
                       int ox, int oy, int tw, int th, bool a8);
    bool renderGradientMasked(ArtVgTask * t, const ArtVgPaint & p, struct mpp_buf * target,
                              int ox, int oy, int tw, int th);
    struct mpp_buf * currentTargetBuf();
    void resetComposite();
    void pushOp(const HwOp & op);
    void logShapeOp(ArtVgTask * t);
    void logTargetOp(RenderCompositor * cmp, const RenderRegion & region, ColorSpace cs);
    void logBeginOp(RenderCompositor * cmp, CompositeMethod method, uint8_t opacity);
    void logEndOp(RenderCompositor * cmp);
    void replayOpsOnCpu();

    SwRenderer * sw_ = nullptr;
    artvg_t * vg_ = nullptr;
    ArtVgLottieCompositor comp_;

    pixel_t * target_data_ = nullptr;
    uint32_t target_stride_ = 0;
    uint32_t target_w_ = 0;
    uint32_t target_h_ = 0;
    ColorSpace target_cs_ = ColorSpace::Unsupported;
    int target_fd_ = -1;
    bool hw_registered_ = false;
    bool hw_target_ = false;
    struct mpp_buf target_buf_ = {};
    artvg_lottie::SurfacePool surfaces_;

    bool frame_hw_ = false;
    bool frame_started_ = false;
    bool hw_commands_ = false;
    bool flushed_ = false;
    uint32_t frame_stamp_ = 0;
    uint32_t frames_ = 0;
    bool cpu_clear_logged_ = false;
    bool flush_logged_ = false;
    char asset_name_[160] = {0};
    char cpu_assets_[192] = {0};
    bool forced_cpu_ = false;
    bool cpu_only_ = false;
    const char * cpu_only_reason_ = "poison";
    bool close_hw_pending_ = false;
    bool hw_failed_ = false;
    artvg_lottie::FallbackReport fallback_;
    const char * target_cpu_reason_ = nullptr;

    RenderRegion vp_ = {0, 0, 0, 0};
    BlendMethod blend_ = BlendMethod::Normal;

    artvg_lottie::RectTracker dirty_;

    bool crop_paths_ = true;
    bool path_cache_ = true;
    int curve_flat_ = 10;
    uint32_t max_frame_ms_ = 0;
    uint64_t slow_frames_ = 0, total_frames_ = 0;
    uint64_t frame_start_us_ = 0;

    bool clip_cache_valid_ = false;
    int clip_cache_x_ = 0, clip_cache_y_ = 0, clip_cache_w_ = 0, clip_cache_h_ = 0;
    std::vector<uint64_t> clip_key_;
    struct mpp_buf * clip_mask_buf_ = nullptr;
    int clip_mask_x_ = 0, clip_mask_y_ = 0, clip_mask_w_ = 0, clip_mask_h_ = 0;

    bool rect_clip_valid_ = false;
    RenderRegion rect_clip_ = {0, 0, 0, 0};

    struct ClipGroupTask {
        ArtVgTask * task;
        artvg_lottie::CropBox box;
    };

    bool clip_group_valid_ = false;
    std::vector<ClipGroupTask> clip_group_tasks_;
    struct mpp_buf * clip_group_buf_ = nullptr;
    struct mpp_buf * clip_group_mask_ = nullptr;
    struct mpp_buf * clip_group_target_ = nullptr;
    uint64_t clip_group_epoch_ = 0;
    int clip_group_tx_ = 0, clip_group_ty_ = 0;
    int clip_group_tw_ = 0, clip_group_th_ = 0;
    int clip_group_x0_ = 0, clip_group_y0_ = 0, clip_group_x1_ = 0, clip_group_y1_ = 0;
    uint64_t clip_mask_epoch_ = 0;
    bool clip_group_enabled_ = true;
    bool clip_cache_enabled_ = true;

    std::vector<ArtVgTask *> tasks_;
    std::vector<ArtVgTask *> prepared_;
    std::vector<ArtVgTask *> rendered_;
    std::vector<HwOp> ops_;
};

ArtVgLottieRenderer::ArtVgLottieRenderer()
{
    const char * forced = getenv("LV_ARTVG_SW_LOTTIE");
    forced_cpu_ = forced && forced[0] != '\0';
    crop_paths_ = env_on("LV_ARTVG_LOTTIE_CROP", true);
    path_cache_ = env_on("LV_ARTVG_LOTTIE_PATHCACHE", true);
    clip_group_enabled_ = env_on("LV_ARTVG_LOTTIE_CLIPGROUP", true);
    clip_cache_enabled_ = env_on("LV_ARTVG_LOTTIE_CLIPCACHE", true);
    {
        const char * ms = getenv("LV_ARTVG_LOTTIE_MAX_FRAME_MS");
        max_frame_ms_ = ms && ms[0] ? (uint32_t)atoi(ms) : 0;
    }
    {
        const char * list = getenv("LV_ARTVG_LOTTIE_CPU_ASSETS");
        if(list && list[0]) {
            strncpy(cpu_assets_, list, sizeof(cpu_assets_) - 1);
            cpu_assets_[sizeof(cpu_assets_) - 1] = '\0';
        }
    }
    {
        const char * flat = getenv("LV_ARTVG_LOTTIE_FLAT");
        int v = flat && flat[0] ? atoi(flat) : 10;
        if(v < 1) v = 1;
        if(v > 255) v = 255;
        curve_flat_ = v;
    }
    sw_ = SwRenderer::gen();
    if(sw_) sw_->ref();

    if(!forced_cpu_) {
        vg_ = artvg_create();
        if(!vg_) artvg_lottie::log("engine=sw (artvg_create failed)");
        else if(env_on("LV_ARTVG_LOTTIE_VPOOL", true)) {
            artvg_enable_vector_buffer_pool(vg_, 1024, 512);
        }
    }
}

ArtVgLottieRenderer::~ArtVgLottieRenderer()
{
    if(frames_ > 0) logFrameSummary();
    releaseHwTarget();
    comp_.release(vg_);
    surfaces_.release(vg_);
    invalidateClipMask();

    for(ArtVgTask * t : tasks_) {
        freePaths(t);
        delete t;
    }
    tasks_.clear();

    if(vg_) {
        artvg_destroy(vg_);
        vg_ = nullptr;
    }
    if(sw_ && sw_->unref() == 0) delete static_cast<RenderMethod *>(sw_);
}

void ArtVgLottieRenderer::resetTargetState()
{
    target_data_ = nullptr;
    target_stride_ = 0;
    target_w_ = 0;
    target_h_ = 0;
    target_cs_ = ColorSpace::Unsupported;
    target_fd_ = -1;
    hw_registered_ = false;
    hw_target_ = false;
    frame_hw_ = false;
    frame_started_ = false;
    hw_commands_ = false;
    flushed_ = false;
    dirty_.reset();
    resetComposite();
    comp_.setMainTarget(nullptr);
}

void ArtVgLottieRenderer::releaseHwTarget()
{
    if(vg_ && hw_registered_ && target_fd_ > 0) artvg_remove_dma_buf(vg_, &target_buf_);
    hw_registered_ = false;
    target_fd_ = -1;
}

void ArtVgLottieRenderer::closeHwContext()
{
    close_hw_pending_ = false;
    if(!vg_) return;

    int keep_fd = target_fd_;
    releaseHwTarget();
    for(ArtVgTask * t : tasks_) freePaths(t);
    comp_.release(vg_);
    surfaces_.release(vg_);
    invalidateClipMask();

    artvg_destroy(vg_);
    vg_ = nullptr;
    target_fd_ = keep_fd;
    hw_target_ = false;
    cpu_only_ = true;
    cpu_only_reason_ = "hw-error";
    target_cpu_reason_ = "hw-error";
    artvg_lottie::log("hw-client=closed asset=%s", assetLabel());
}

bool ArtVgLottieRenderer::assetInCpuList(const char * asset) const
{
    if(!cpu_assets_[0] || !asset || !asset[0]) return false;

    const char * base = strrchr(asset, '/');
    base = base ? base + 1 : asset;
    size_t base_len = strlen(base);

    const char * p = cpu_assets_;
    while(*p) {
        const char * end = strchr(p, ',');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        if(len == base_len && strncmp(p, base, len) == 0) return true;
        if(!end) break;
        p = end + 1;
    }
    return false;
}

bool ArtVgLottieRenderer::selectHwTarget(int dma_fd)
{
    if(!vg_ || dma_fd <= 0 || target_cs_ != ColorSpace::ARGB8888) return false;
    if(!target_data_ || target_w_ == 0 || target_h_ == 0 || target_stride_ < target_w_ * 4) {
        return false;
    }

    releaseHwTarget();

    memset(&target_buf_, 0, sizeof(target_buf_));
    target_buf_.buf_type = MPP_DMA_BUF_FD;
    target_buf_.fd[0] = dma_fd;
    target_buf_.fd[1] = -1;
    target_buf_.fd[2] = -1;
    target_buf_.stride[0] = target_stride_;
    target_buf_.size.width = target_w_;
    target_buf_.size.height = target_h_;
    target_buf_.format = MPP_FMT_ARGB_8888;
    target_buf_.flags = MPP_BUF_IS_PREMULTIPLY;
    target_buf_.crop_en = 0;

    if(artvg_add_dma_buf(vg_, &target_buf_) != ARTVG_SUCCESS) return false;
    target_fd_ = dma_fd;
    hw_registered_ = true;

    if(env_on("LV_ARTVG_LOTTIE_EPOOL", true)) {
        uint32_t edge_size = target_h_ * 256u * 3u;
        if(edge_size < 4096u) edge_size = 4096u;
        artvg_enable_edge_buffer_pool(vg_, edge_size);
    }

    comp_.setMainTarget(&target_buf_);
    return true;
}

bool ArtVgLottieRenderer::target(pixel_t * data, uint32_t stride, uint32_t w, uint32_t h,
                                 ColorSpace cs, int dma_fd)
{
    if(!sw_) return false;
    if(!sw_->target(data, stride, w, h, cs)) return false;

    resetClipGroup();
    releaseHwTarget();
    resetTargetState();

    target_data_ = data;
    target_stride_ = stride * 4;
    target_w_ = w;
    target_h_ = h;
    target_cs_ = cs;
    vp_ = {0, 0, (int32_t)w, (int32_t)h};

    target_cpu_reason_ = nullptr;
    if(forced_cpu_) {
        target_cpu_reason_ = "forced";
    }
    else if(cpu_only_ || poisonHit(asset_name_)) {
        cpu_only_ = true;
        target_cpu_reason_ = cpu_only_reason_;
    }
    else {
        hw_target_ = selectHwTarget(dma_fd);
        if(!hw_target_) {
            target_cpu_reason_ = (dma_fd <= 0) ? "non-dmabuf" :
                                 (cs != ColorSpace::ARGB8888) ? "colorspace" : "artvg-add-fd";
        }
    }

    if(!hw_target_ && dma_fd > 0) target_fd_ = dma_fd;

    if(hw_target_) {
        artvg_lottie::log("target fd=%d stride=%u %ux%u mode=artvg asset=%s", dma_fd,
                         (unsigned)stride, (unsigned)w, (unsigned)h, asset_name_);
    }
    else {
        artvg_lottie::log("target fd=%d stride=%u %ux%u mode=cpu reason=%s asset=%s", dma_fd,
                         (unsigned)stride, (unsigned)w, (unsigned)h,
                         target_cpu_reason_ ? target_cpu_reason_ : "unknown", asset_name_);
    }
    return true;
}

void ArtVgLottieRenderer::clearTargetCpu()
{
    if(!target_data_ || target_stride_ == 0 || target_h_ == 0) return;
    memset(target_data_, 0, (size_t)target_stride_ * target_h_);
    addDirtyRect(0, 0, (int)target_w_ - 1, (int)target_h_ - 1);
    if(!cpu_clear_logged_) {
        cpu_clear_logged_ = true;
        artvg_lottie::log("clear=cpu asset=%s", assetLabel());
    }
}

void ArtVgLottieRenderer::fallbackAsset(const char * reason)
{
    fallback_.fallback(reason, assetLabel());
}

void ArtVgLottieRenderer::logFrameSummary()
{
    const char * mode = "artvg";
    if(forced_cpu_) mode = "cpu-forced";
    else if(fallback_.active()) mode = "cpu-fallback";
    else if(!hw_target_) mode = "cpu-target";
    const char * engine = (strcmp(mode, "artvg") == 0) ? "artvg" : "cpu";

    char reasons[160] = {0};
    fallback_.summary(reasons, sizeof(reasons));
    artvg_lottie::log("frames=%u engine=%s mode=%s asset=%s fallback_count=%u%s%s t_ms=%llu",
                     (unsigned)frames_, engine, mode, assetLabel(), (unsigned)fallback_.total(),
                     reasons[0] ? " reasons=" : "", reasons,
                     (unsigned long long)(artvg_lottie::prof_now_us() / 1000));
}

void ArtVgLottieRenderer::resetComposite()
{
    comp_.resetFrame();
}

struct mpp_buf * ArtVgLottieRenderer::currentTargetBuf()
{
    struct mpp_buf * buf = comp_.surface();
    return buf ? buf : (hw_target_ ? &target_buf_ : nullptr);
}

void ArtVgLottieRenderer::fallbackToCpuFrame(const char * reason)
{
    if(fallback_.active()) return;
    fallbackAsset(reason);

    if(frame_hw_) {
        if(!hw_failed_ && frame_started_ && (hw_commands_ || flushed_)) {
            if(!flushed_) artvg_flush(vg_);
            artvg_wait_finish(vg_);
        }
        invalidateTarget();
    }

    frame_hw_ = false;
    hw_commands_ = false;
    flushed_ = false;
    resetClipGroup();
    clearTargetCpu();

    replayOpsOnCpu();
}

void ArtVgLottieRenderer::handleHwFailure(const char * op)
{
    artvg_lottie::log("hw-error op=%s asset=%s", op, assetLabel());
    poisonAsset(assetLabel(), op);
    cpu_only_ = true;
    cpu_only_reason_ = "hw-error";
    hw_failed_ = true;
    fallbackToCpuFrame("hw-error");
    close_hw_pending_ = true;
}

void ArtVgLottieRenderer::pushOp(const HwOp & op)
{
    if(!frame_hw_) return;
    ops_.push_back(op);
}

void ArtVgLottieRenderer::logShapeOp(ArtVgTask * t)
{
    HwOp op;
    op.kind = HwOp::Shape;
    op.task = t;
    pushOp(op);
}

void ArtVgLottieRenderer::logTargetOp(RenderCompositor * cmp, const RenderRegion & region,
                                      ColorSpace cs)
{
    HwOp op;
    op.kind = HwOp::Target;
    op.cmp = cmp;
    op.region = region;
    op.cs = cs;
    pushOp(op);
}

void ArtVgLottieRenderer::logBeginOp(RenderCompositor * cmp, CompositeMethod method,
                                     uint8_t opacity)
{
    HwOp op;
    op.kind = HwOp::Begin;
    op.cmp = cmp;
    op.method = method;
    op.opacity = opacity;
    pushOp(op);
}

void ArtVgLottieRenderer::logEndOp(RenderCompositor * cmp)
{
    HwOp op;
    op.kind = HwOp::End;
    op.cmp = cmp;
    pushOp(op);
}

void ArtVgLottieRenderer::replayOpsOnCpu()
{
    if(!sw_) return;

    for(const HwOp & op : ops_) {
        switch(op.kind) {
            case HwOp::Shape: {
                ArtVgTask * t = op.task;
                if(!t || !ensureSwData(t)) break;
                sw_->blend(t->blend);
                sw_->renderShape(t->sw_data);
                t->sw_rendered = true;
                break;
            }
            case HwOp::Target: {
                RenderCompositor * sw_cmp = sw_->target(op.region, op.cs);
                comp_.bindSwCompositor(op.cmp, sw_cmp);
                break;
            }
            case HwOp::Begin: {
                RenderCompositor * sw_cmp = comp_.swCompositor(op.cmp);
                sw_->beginComposite(sw_cmp, op.method, op.opacity);
                break;
            }
            case HwOp::End: {
                RenderCompositor * sw_cmp = comp_.swCompositor(op.cmp);
                sw_->endComposite(sw_cmp);
                break;
            }
        }
    }
}

void ArtVgLottieRenderer::invalidateTarget()
{
    if(target_fd_ <= 0 || !target_data_ || target_stride_ == 0 || target_h_ == 0) return;
    dmabuf_sync_range(target_fd_, (unsigned char *)target_data_,
                      (int)(target_stride_ * target_h_), CACHE_INVALID);
}

void ArtVgLottieRenderer::addDirtyRect(int x1, int y1, int x2, int y2)
{
    dirty_.add(x1, y1, x2, y2);
}

void ArtVgLottieRenderer::addDirtyRegion(const RenderRegion & r)
{
    dirty_.add_region(r);
}

void ArtVgLottieRenderer::flushDirty()
{
    if(!dirty_.valid()) return;
    if(target_fd_ <= 0 || !target_data_ || target_stride_ == 0 || target_h_ == 0) {
        dirty_.reset();
        return;
    }

    int dx1, dy1, dx2, dy2;
    dirty_.bounds(&dx1, &dy1, &dx2, &dy2);
    dirty_.reset();

    int x1 = dx1 < 0 ? 0 : dx1;
    int y1 = dy1 < 0 ? 0 : dy1;
    int x2 = dx2 >= (int)target_w_ ? (int)target_w_ - 1 : dx2;
    int y2 = dy2 >= (int)target_h_ ? (int)target_h_ - 1 : dy2;
    if(x1 > x2 || y1 > y2) return;

#if LV_DRAW_CACHE_LINE_SIZE > 0
    const uint32_t line = LV_DRAW_CACHE_LINE_SIZE;
    uint32_t offset = ((uint32_t)x1 * 4) & ~(line - 1);
    uint32_t end = (((uint32_t)x2 + 1) * 4 + line - 1) & ~(line - 1);
#else
    uint32_t offset = (uint32_t)x1 * 4;
    uint32_t end = ((uint32_t)x2 + 1) * 4;
#endif
    if(end > target_stride_) end = target_stride_;
    if(offset >= end) return;

    uint8_t * start = (uint8_t *)target_data_ + (uint32_t)y1 * target_stride_ + offset;
    dmabuf_sync_rect(target_fd_, (unsigned long)start, DMA_BUF_ADDR_VIRT, (int)(end - offset),
                     y2 - y1 + 1, (int)target_stride_, CACHE_CLEAN);
    if(!flush_logged_) {
        flush_logged_ = true;
        artvg_lottie::log("cpu-flush asset=%s rect=%d,%d %dx%d", assetLabel(), x1, y1,
                         x2 - x1 + 1, y2 - y1 + 1);
    }
}

bool ArtVgLottieRenderer::preRender()
{
    if(!target_data_ || target_w_ == 0 || target_h_ == 0) return false;

    for(ArtVgTask * t : prepared_) t->sw_rendered = false;
    prepared_.clear();
    rendered_.clear();
    ops_.clear();
    frame_stamp_++;
    resetClipGroup();
    resetComposite();

    frame_hw_ = hwActive();
    frame_started_ = true;
    hw_commands_ = false;
    flushed_ = false;
    frame_start_us_ = max_frame_ms_ ? prof_now_us() : 0;

    sw_->preRender();
    return true;
}

ArtVgTask * ArtVgLottieRenderer::newTask(RenderData data)
{
    ArtVgTask * t = getTask(data);
    if(t) return t;
    t = new ArtVgTask;
    tasks_.push_back(t);
    return t;
}

void ArtVgLottieRenderer::forgetTask(ArtVgTask * t)
{
    for(auto it = prepared_.begin(); it != prepared_.end(); ++it) {
        if(*it == t) { prepared_.erase(it); break; }
    }
    for(auto it = rendered_.begin(); it != rendered_.end(); ++it) {
        if(*it == t) { rendered_.erase(it); break; }
    }
    for(auto it = tasks_.begin(); it != tasks_.end(); ++it) {
        if(*it == t) { tasks_.erase(it); break; }
    }
}

void ArtVgLottieRenderer::freePaths(ArtVgTask * t)
{
    artvg_lottie::PaintBuilder paint(vg_);
    paint.release(&t->fill);
    paint.release(&t->stroke);
    t->hw = false;
}

void ArtVgLottieRenderer::markPrepared(ArtVgTask * t)
{
    for(ArtVgTask * p : prepared_) {
        if(p == t) return;
    }
    prepared_.push_back(t);
}

void ArtVgLottieRenderer::markRendered(ArtVgTask * t)
{
    if(t->frame_stamp == frame_stamp_) return;
    t->frame_stamp = frame_stamp_;
    t->sw_rendered = false;
    rendered_.push_back(t);
}

RenderData ArtVgLottieRenderer::prepareSwTask(ArtVgTask * t, uint8_t opacity,
                                              RenderUpdateFlag flags, bool clipper)
{
    if(!t || !t->rshape || !sw_) return nullptr;

    Array<RenderData> sw_clips;
    sw_clips.reserve((uint32_t)t->clip_tasks.size());
    for(ArtVgTask * clip : t->clip_tasks) {
        if(!ensureSwData(clip)) return nullptr;
        sw_clips.push(clip->sw_data);
    }
    t->sw_data = sw_->prepare(*t->rshape, t->sw_data, t->transform, sw_clips, opacity, flags,
                              clipper);
    return t->sw_data;
}

bool ArtVgLottieRenderer::ensureSwData(ArtVgTask * t)
{
    if(!t) return false;
    if(t->sw_data) return true;
    return prepareSwTask(t, t->opacity, static_cast<RenderUpdateFlag>(t->flags),
                         t->clipper) != nullptr;
}

RenderData ArtVgLottieRenderer::prepareSwCurrent(ArtVgTask * t, Array<RenderData> & clips,
                                                 uint8_t opacity, RenderUpdateFlag flags,
                                                 bool clipper)
{
    if(!t || !t->rshape || !sw_) return nullptr;

    t->clip_tasks.clear();
    for(uint32_t i = 0; i < clips.count; i++) {
        ArtVgTask * clip = getTask(clips[i]);
        if(clip) t->clip_tasks.push_back(clip);
    }
    t->opacity = opacity;
    t->flags = (uint8_t)flags;
    t->clipper = clipper;

    return prepareSwTask(t, opacity, flags, clipper);
}

void ArtVgLottieRenderer::convertPreparedToSw()
{
    for(ArtVgTask * t : prepared_) ensureSwData(t);
}

bool ArtVgLottieRenderer::clipsContained(const ArtVgTask * t, Array<RenderData> & clips)
{
    if(!t || !t->rshape) return false;

    for(uint32_t i = 0; i < clips.count; i++) {
        ArtVgTask * clip = getTask(clips[i]);
        if(!clip || !clip->rshape) return false;

        float min_x, min_y, max_x, max_y;
        if(!rect_shape(*clip->rshape, &min_x, &min_y, &max_x, &max_y)) return false;

        Matrix inv;
        if(!inverse(&clip->transform, &inv)) return false;
        Matrix to_clip = t->transform * inv;

        const Array<Point> & pts = t->rshape->path.pts;
        if(pts.count == 0) return true;
        for(uint32_t p = 0; p < pts.count; p++) {
            float x, y;
            transform_point(to_clip, pts[p].x, pts[p].y, &x, &y);
            if(x < min_x - 0.01f || x > max_x + 0.01f ||
               y < min_y - 0.01f || y > max_y + 0.01f) return false;
        }

        if(t->stroke.has_bounds) {
            float cx[4] = {t->stroke.bounds_x1, t->stroke.bounds_x1,
                           t->stroke.bounds_x2, t->stroke.bounds_x2};
            float cy[4] = {t->stroke.bounds_y1, t->stroke.bounds_y2,
                           t->stroke.bounds_y1, t->stroke.bounds_y2};
            for(uint32_t c = 0; c < 4; c++) {
                float x, y;
                transform_point(inv, cx[c], cy[c], &x, &y);
                if(x < min_x - 0.01f || x > max_x + 0.01f ||
                   y < min_y - 0.01f || y > max_y + 0.01f) return false;
            }
        }
    }
    return true;
}

bool ArtVgLottieRenderer::resolveClips(ArtVgTask * t, Array<RenderData> & clips)
{
    t->clip_tasks.clear();
    for(uint32_t i = 0; i < clips.count; i++) {
        ArtVgTask * clip = getTask(clips[i]);
        if(!clip || !clip->hw || !clip->fill.path) return false;
        t->clip_tasks.push_back(clip);
    }
    return true;
}

RenderData ArtVgLottieRenderer::prepare(const RenderShape & rshape, RenderData data,
                                        const Matrix & transform, Array<RenderData> & clips,
                                        uint8_t opacity, RenderUpdateFlag flags, bool clipper)
{
    if(!sw_) return nullptr;

    ArtVgTask * t = newTask(data);
    t->rshape = &rshape;
    t->transform = transform;
    t->opacity = opacity;
    t->flags = (uint8_t)flags;
    t->clipper = clipper;
    t->stroke_first = (rshape.stroke && rshape.stroke->strokeFirst);

    const bool path_dirty = !path_cache_ || (flags & RenderUpdateFlag::Path) != 0;
    const bool stroke_dirty = !path_cache_ || path_dirty ||
                              (flags & (RenderUpdateFlag::Stroke |
                                        RenderUpdateFlag::Transform |
                                        RenderUpdateFlag::GradientStroke)) != 0;

    const bool hw = hwActive();
    const char * unsupported = nullptr;
    bool stroke_active = !clipper && stroke_visible(rshape, opacity);

    if(hw && !clipper) {
        t->fill.gradient = false;
        t->fill.grad_translucent = false;
        t->stroke.gradient = false;
        t->stroke.grad_translucent = false;
        if(rshape.fill) {
            if(rshape.fill->type() != Type::LinearGradient) unsupported = "radial-gradient";
            else if(!artvg_lottie::PaintBuilder(vg_).build_gradient(&t->fill, rshape.fill))
                unsupported = "gradient";
        }
        if(!unsupported && stroke_active && rshape.stroke->fill) {
            if(rshape.stroke->fill->type() != Type::LinearGradient) unsupported = "radial-gradient";
            else if(!artvg_lottie::PaintBuilder(vg_).build_gradient(&t->stroke, rshape.stroke->fill))
                unsupported = "gradient";
        }
    }

    if(!hw || unsupported) {
        if(unsupported) fallbackAsset(unsupported);
        freePaths(t);
        convertPreparedToSw();
        t->sw_data = prepareSwCurrent(t, clips, opacity, flags, clipper);
        markPrepared(t);
        return t;
    }

    if(clipper) {
        if(t->sw_data) {
            sw_->dispose(t->sw_data);
            t->sw_data = nullptr;
        }
        t->clip_tasks.clear();
        bool built = true;
        if(rshape.path.cmds.count == 0) {
            built = false;
        }
        else if(path_dirty || !t->fill.path) {
            built = artvg_lottie::PaintBuilder(vg_).build_path(&t->fill, rshape);
        }
        if(built) t->fill.rule = rshape.rule;
        if(!built) {
            fallbackAsset("clip");
            freePaths(t);
            convertPreparedToSw();
            t->sw_data = prepareSwCurrent(t, clips, opacity, flags, clipper);
            markPrepared(t);
            return t;
        }
        t->hw = true;
        markPrepared(t);
        return t;
    }

    if(!clipper) {
        if(t->fill.gradient) {
            if(t->fill.grad.count == 1) {
                uint32_t color = t->fill.grad.colors[0];
                t->fill.gradient = false;
                t->fill.grad_translucent = false;
                t->fill.rgb = color & 0x00FFFFFFu;
                t->fill.alpha = mul_opacity(opacity, (uint8_t)(color >> 24));
            }
            else {
                t->fill.alpha = opacity;
                t->fill.rgb = 0;
            }
        }
        else {
            uint8_t r = 0, g = 0, b = 0, a = 0;
            rshape.fillColor(&r, &g, &b, &a);
            t->fill.alpha = mul_opacity(opacity, a);
            t->fill.rgb = ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
        }

        if(stroke_active) {
            if(t->stroke.gradient) {
                if(t->stroke.grad.count == 1) {
                    uint32_t color = t->stroke.grad.colors[0];
                    t->stroke.gradient = false;
                    t->stroke.grad_translucent = false;
                    t->stroke.rgb = color & 0x00FFFFFFu;
                    t->stroke.alpha = mul_opacity(opacity, (uint8_t)(color >> 24));
                }
                else {
                    t->stroke.alpha = opacity;
                    t->stroke.rgb = 0;
                }
            }
            else {
                uint8_t r = 0, g = 0, b = 0, a = 0;
                rshape.strokeColor(&r, &g, &b, &a);
                t->stroke.alpha = mul_opacity(opacity, a);
                t->stroke.rgb = ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
            }
        }
    }

    if(t->sw_data) {
        sw_->dispose(t->sw_data);
        t->sw_data = nullptr;
    }

    bool built = true;
    const char * fail_stage = nullptr;
    if(rshape.path.cmds.count == 0) {
        artvg_lottie::PaintBuilder(vg_).release(&t->fill);
        artvg_lottie::PaintBuilder(vg_).release(&t->stroke);
        stroke_active = false;
    }
    else if(path_dirty || !t->fill.path) {
        bool ok = artvg_lottie::PaintBuilder(vg_).build_path(&t->fill, rshape);
        if(!ok) {
            built = false;
            fail_stage = "fill-path";
        }
    }

    if(built) t->fill.rule = rshape.rule;

    if(built && stroke_active) {
        if(stroke_dirty || !t->stroke.path) {
            bool ok = artvg_lottie::PaintBuilder(vg_).build_stroke(t);
            if(!ok) {
                built = false;
                fail_stage = "stroke";
            }
        }
    }
    else if(!stroke_active && t->stroke.path) {
        artvg_lottie::PaintBuilder(vg_).release(&t->stroke);
    }

    if(built) {
        if(clips.count == 0 || clipsContained(t, clips)) t->clip_tasks.clear();
        else if(!resolveClips(t, clips)) {
            built = false;
            unsupported = "clip";
            fail_stage = "clips";
        }
    }

    t->vp_clipped = vp_.x > 0 || vp_.y > 0 || vp_.x + vp_.w < (int)target_w_ ||
                    vp_.y + vp_.h < (int)target_h_;
    t->vp_clip = t->vp_clipped ? vp_ : RenderRegion{0, 0, 0, 0};

    if(!built) {
        artvg_lottie::log("prepare-fail asset=%s stage=%s cmds=%u pts=%u fill=%d stroke=%d "
                          "stroke_w=%.2f clips=%u clip_hw=%u opacity=%u flags=%u",
                          assetLabel(), fail_stage ? fail_stage : (unsupported ? unsupported : "path"),
                          (unsigned)rshape.path.cmds.count, (unsigned)rshape.path.pts.count,
                          (int)(t->fill.path != nullptr), (int)(t->stroke.path != nullptr),
                          rshape.stroke ? (double)rshape.stroke->width : 0.0,
                          (unsigned)clips.count, (unsigned)t->clip_tasks.size(),
                          (unsigned)opacity, (unsigned)flags);
        fallbackAsset(unsupported ? unsupported : "path");
        freePaths(t);
        convertPreparedToSw();
        t->sw_data = prepareSwCurrent(t, clips, opacity, flags, clipper);
        markPrepared(t);
        return t;
    }
    t->hw = true;
    markPrepared(t);
    return t;
}

RenderData ArtVgLottieRenderer::prepare(RenderSurface * surface, RenderData data,
                                        const Matrix & transform, Array<RenderData> & clips,
                                        uint8_t opacity, RenderUpdateFlag flags)
{
    if(!sw_) return nullptr;

    ArtVgTask * t = newTask(data);
    t->rshape = nullptr;
    t->transform = transform;
    t->opacity = opacity;
    t->flags = (uint8_t)flags;
    if(hwActive()) fallbackAsset("image");
    freePaths(t);
    convertPreparedToSw();
    t->sw_data = sw_->prepare(surface, t->sw_data, transform, clips, opacity, flags);
    markPrepared(t);
    return t;
}

bool ArtVgLottieRenderer::renderGradientMasked(ArtVgTask * t, const ArtVgPaint & p,
                                               struct mpp_buf * target, int tx, int ty,
                                               int tw, int th)
{
    if(!p.path) return true;
    if(!target) return true;

    artvg_lottie::CropBox box;
    if(!artvg_lottie::crop_box(artvg_lottie::PaintBuilder(vg_).region(t, p, target_w_, target_h_),
                               tx, ty, tw, th, 1, t->vp_clipped, t->vp_clip, &box)) return true;
    if(!clampRectClip(&box, tx, ty)) return true;
    int x0 = box.x;
    int y0 = box.y;
    int w = box.w;
    int h = box.h;

    struct mpp_buf * tex = surfaces_.acquire(vg_, artvg_lottie::SurfacePool::Slot::GradTex,
                                             w, h, MPP_FMT_ARGB_8888);
    struct mpp_buf * mask = surfaces_.acquire(vg_, artvg_lottie::SurfacePool::Slot::GradMask,
                                              w, h, MPP_FMT_A8);
    if(!tex || !mask) return false;

    Matrix m = t->transform * p.fill_transform;
    float dx1, dy1, dx2, dy2;
    transform_point(m, p.grad_x1, p.grad_y1, &dx1, &dy1);
    transform_point(m, p.grad_x2, p.grad_y2, &dx2, &dy2);
    float ox = (float)(tx + x0);
    float oy = (float)(ty + y0);

    artvg_gradient_t grad = p.grad;
    grad.start.x = (int32_t)lroundf(dx1 - ox);
    grad.start.y = (int32_t)lroundf(dy1 - oy);
    grad.end.x = (int32_t)lroundf(dx2 - ox);
    grad.end.y = (int32_t)lroundf(dy2 - oy);
    if(grad.end.x == grad.start.x && grad.end.y == grad.start.y) {
        artvg_lottie::collapse_gradient(&grad);
    }

    artvg_ctrl_t fill_ctrl = {};
    if(artvg_fill_gradient(vg_, tex, &fill_ctrl, &grad) != ARTVG_SUCCESS) return false;

    if(artvg_clear(vg_, mask, 0) != ARTVG_SUCCESS) return false;

    artvg_matrix_t mm = artvg_lottie::paint_matrix(t->transform, p.device_path, tx + x0,
                                                   ty + y0);

    artvg_gradient_t white = artvg_lottie::white_gradient();

    artvg_vector_ctl_t vector = {};
    vector.fill_rule = (p.rule == FillRule::EvenOdd) ? ARTVG_FILL_EVEN_ODD : ARTVG_FILL_NON_ZERO;
    vector.curve_flat_limit = curve_flat_;

    artvg_ctrl_t mask_ctrl = {};
    if(artvg_draw_path(vg_, mask, p.path, &mm, &mask_ctrl, &white, &vector) != ARTVG_SUCCESS) {
        return false;
    }
    uint8_t out_premul = (target == &target_buf_) ? 1 : 0;
    if(!artvg_lottie::blit_cropped(vg_, tex, 0, 0, w, h, target, x0, y0, mask, p.alpha,
                                   out_premul, ARTVG_BLEND_SRC_OVER)) return false;
    hw_commands_ = true;
    return true;
}

bool ArtVgLottieRenderer::cropPaintTarget(const ArtVgTask * t, const ArtVgPaint & p,
                                          struct mpp_buf * dst, int tx, int ty,
                                          int tw, int th)
{
    artvg_lottie::CropBox box;
    if(!artvg_lottie::crop_box(artvg_lottie::PaintBuilder(vg_).region(t, p, target_w_, target_h_),
                               tx, ty, tw, th, 1, t->vp_clipped, t->vp_clip, &box)) return false;
    if(!clampRectClip(&box, tx, ty)) return false;
    dst->crop_en = 1;
    dst->crop.x = box.x;
    dst->crop.y = box.y;
    dst->crop.width = box.w;
    dst->crop.height = box.h;
    return true;
}

bool ArtVgLottieRenderer::renderPaintHw(ArtVgTask * t, const ArtVgPaint & p,
                                        struct mpp_buf * target, int tx, int ty,
                                        int tw, int th, bool a8)
{
    if(!p.path) return true;
    if(!target) return true;

    uint8_t alpha = p.alpha;
    if(alpha == 0) return true;

    struct mpp_buf crop = *target;
    int crop_x = 0, crop_y = 0;
    if(crop_paths_) {
        if(!cropPaintTarget(t, p, &crop, tx, ty, tw, th)) return true;
        crop_x = crop.crop.x;
        crop_y = crop.crop.y;
    }

    if(p.gradient) {
        if(a8) return false;
        if(p.grad_translucent) return renderGradientMasked(t, p, target, tx, ty, tw, th);
    }

    artvg_ctrl_t ctrl = {};
    ctrl.src_alpha_mode = ARTVG_ALPHA_MIXED;
    ctrl.src_global_alpha = alpha;
    ctrl.blend_output_premul = (target == &target_buf_) ? 1 : 0;
    ctrl.alpha_en = 1;
    ctrl.alpha_rules = ARTVG_BLEND_SRC_OVER;

    artvg_gradient_t gradient = {};
    if(a8) {
        gradient = artvg_lottie::white_gradient();
    }
    else if(p.gradient) {
        gradient = p.grad;
        Matrix m = t->transform * p.fill_transform;
        float x1, y1, x2, y2;
        transform_point(m, p.grad_x1, p.grad_y1, &x1, &y1);
        transform_point(m, p.grad_x2, p.grad_y2, &x2, &y2);
        x1 -= tx + crop_x;
        y1 -= ty + crop_y;
        x2 -= tx + crop_x;
        y2 -= ty + crop_y;

        float dx = x2 - x1;
        float dy = y2 - y1;
        if(dx * dx + dy * dy < 1e-4f) {
            uint32_t color = artvg_lottie::collapse_gradient(&gradient);
            alpha = mul_opacity(alpha, (uint8_t)(color >> 24));
            ctrl.src_global_alpha = alpha;
            gradient.colors[0] = 0xFF000000u | (color & 0x00FFFFFFu);
        }
        else {
            gradient.start.x = (int32_t)lroundf(x1);
            gradient.start.y = (int32_t)lroundf(y1);
            gradient.end.x = (int32_t)lroundf(x2);
            gradient.end.y = (int32_t)lroundf(y2);
        }
    }
    else {
        gradient = artvg_lottie::solid_gradient(0xFF000000u | p.rgb);
    }

    artvg_vector_ctl_t vector = {};
    vector.fill_rule = (p.rule == FillRule::EvenOdd) ? ARTVG_FILL_EVEN_ODD : ARTVG_FILL_NON_ZERO;
    vector.curve_flat_limit = curve_flat_;

    artvg_matrix_t matrix = artvg_lottie::paint_matrix(t->transform, p.device_path,
                                                       tx + crop_x, ty + crop_y);

    artvg_error_t err = artvg_draw_path(vg_, &crop, p.path, &matrix, &ctrl, &gradient,
                                        &vector);
    if(err != ARTVG_SUCCESS) {
        artvg_lottie::log("draw-path failed err=%d asset=%s", (int)err, assetLabel());
        return false;
    }
    hw_commands_ = true;
    return true;
}

bool ArtVgLottieRenderer::renderPaintsHw(ArtVgTask * t)
{
    struct mpp_buf * target = currentTargetBuf();
    if(!target) return true;

    int tx = comp_.offsetX();
    int ty = comp_.offsetY();
    int tw = comp_.active() ? comp_.surfaceWidth() : (int)target_w_;
    int th = comp_.active() ? comp_.surfaceHeight() : (int)target_h_;
    bool a8 = comp_.active() && comp_.surfaceIsA8();

    if(t->stroke_first) {
        if(t->stroke.path && !renderPaintHw(t, t->stroke, target, tx, ty, tw, th, a8)) return false;
        if(t->fill.path && !renderPaintHw(t, t->fill, target, tx, ty, tw, th, a8)) return false;
    }
    else {
        if(t->fill.path && !renderPaintHw(t, t->fill, target, tx, ty, tw, th, a8)) return false;
        if(t->stroke.path && !renderPaintHw(t, t->stroke, target, tx, ty, tw, th, a8)) return false;
    }
    return true;
}

bool ArtVgLottieRenderer::clipMaskMatches(const ArtVgTask * t, int ox, int oy, int w,
                                          int h) const
{
    if(!clip_cache_valid_ || ox != clip_cache_x_ || oy != clip_cache_y_ ||
       w != clip_cache_w_ || h != clip_cache_h_) return false;
    if(clip_key_.size() != t->clip_tasks.size()) return false;

    for(size_t i = 0; i < clip_key_.size(); i++) {
        const ArtVgTask * clip = t->clip_tasks[i];
        if(!clip->rshape) return false;
        uint64_t key = clip_geometry_hash(*clip->rshape, clip->transform, clip->fill.rule);
        if(key != clip_key_[i]) return false;
    }
    return true;
}

void ArtVgLottieRenderer::rememberClipMask(const ArtVgTask * t, int ox, int oy, int w, int h)
{
    clip_key_.clear();
    for(ArtVgTask * clip : t->clip_tasks) {
        clip_key_.push_back(clip->rshape ?
            clip_geometry_hash(*clip->rshape, clip->transform, clip->fill.rule) : 0);
    }
    clip_cache_valid_ = true;
    clip_cache_x_ = ox;
    clip_cache_y_ = oy;
    clip_cache_w_ = w;
    clip_cache_h_ = h;
}

void ArtVgLottieRenderer::invalidateClipMask()
{
    clip_cache_valid_ = false;
    clip_key_.clear();
}

bool ArtVgLottieRenderer::buildClipMask(ArtVgTask * t, int ox, int oy, int w, int h,
                                        struct mpp_buf ** mask_out)
{
    if(clip_cache_enabled_ && clipMaskMatches(t, ox, oy, w, h) && clip_mask_buf_) {
        *mask_out = clip_mask_buf_;
        return true;
    }

    /* The mask only has to cover the union of the clip paths. Keeping it
     * compact makes the A8 fill (and the later masked sample) local instead
     * of touching the full target for every clip group. */
    int bx0 = INT_MAX, by0 = INT_MAX, bx1 = INT_MIN, by1 = INT_MIN;
    bool compact = (ox == 0 && oy == 0) && !comp_.active();
    if(compact) {
        for(ArtVgTask * clip : t->clip_tasks) {
            if(clip->fill.device_path || clip->fill.gradient) {
                compact = false;
                break;
            }
        }
    }
    for(ArtVgTask * clip : t->clip_tasks) {
        if(!compact) break;
        if(!clip->rshape || clip->rshape->path.pts.count == 0) continue;
        float min_x = FLT_MAX, min_y = FLT_MAX, max_x = -FLT_MAX, max_y = -FLT_MAX;
        for(uint32_t i = 0; i < clip->rshape->path.pts.count; i++) {
            float x, y;
            transform_point(clip->transform, clip->rshape->path.pts[i].x,
                            clip->rshape->path.pts[i].y, &x, &y);
            if(x < min_x) min_x = x;
            if(y < min_y) min_y = y;
            if(x > max_x) max_x = x;
            if(y > max_y) max_y = y;
        }
        if(max_x < min_x || max_y < min_y) continue;
        int cx0 = (int)floorf(min_x) + ox, cy0 = (int)floorf(min_y) + oy;
        int cx1 = (int)ceilf(max_x) + ox, cy1 = (int)ceilf(max_y) + oy;
        if(cx0 < bx0) bx0 = cx0;
        if(cy0 < by0) by0 = cy0;
        if(cx1 > bx1) bx1 = cx1;
        if(cy1 > by1) by1 = cy1;
    }
    if(!compact || bx1 <= bx0 || by1 <= by0) {
        bx0 = 0;
        by0 = 0;
        bx1 = w;
        by1 = h;
    }
    else {
        bx0 -= 2;
        by0 -= 2;
        bx1 += 2;
        by1 += 2;
    }
    if(bx0 < 0) bx0 = 0;
    if(by0 < 0) by0 = 0;
    if(bx1 > w) bx1 = w;
    if(by1 > h) by1 = h;
    int bw = bx1 - bx0, bh = by1 - by0;
    if(bw <= 0 || bh <= 0) return false;

    struct mpp_buf * mask = surfaces_.acquire(vg_, artvg_lottie::SurfacePool::Slot::ClipMask,
                                              w, h, MPP_FMT_A8);
    if(!mask) return false;
    *mask_out = mask;
    clip_mask_buf_ = mask;
    clip_mask_x_ = bx0;
    clip_mask_y_ = by0;
    clip_mask_w_ = bw;
    clip_mask_h_ = bh;
    clip_mask_epoch_++;

    mask->crop_en = 1;
    mask->crop.x = 0;
    mask->crop.y = 0;
    mask->crop.width = bw;
    mask->crop.height = bh;
    if(artvg_clear(vg_, mask, 0) != ARTVG_SUCCESS) return false;

    artvg_gradient_t white = artvg_lottie::white_gradient();

    artvg_vector_ctl_t vector = {};
    vector.curve_flat_limit = curve_flat_;

    bool first = true;
    for(ArtVgTask * clip : t->clip_tasks) {
        if(!clip->fill.path) return false;

        artvg_matrix_t m = artvg_lottie::paint_matrix(clip->transform,
                                                       clip->fill.device_path, ox + bx0,
                                                       oy + by0);

        artvg_ctrl_t ctrl = {};
        ctrl.src_alpha_mode = ARTVG_ALPHA_MIXED;
        ctrl.src_global_alpha = 255;
        ctrl.blend_output_premul = 0;
        ctrl.alpha_en = 1;
        ctrl.alpha_rules = first ? ARTVG_BLEND_SRC_OVER : ARTVG_BLEND_SRC_IN;

        vector.fill_rule = (clip->fill.rule == FillRule::EvenOdd) ?
                           ARTVG_FILL_EVEN_ODD : ARTVG_FILL_NON_ZERO;

        if(artvg_draw_path(vg_, mask, clip->fill.path, &m, &ctrl, &white, &vector) !=
           ARTVG_SUCCESS) return false;
        first = false;
    }
    rememberClipMask(t, ox, oy, w, h);
    hw_commands_ = true;
    return true;
}

bool ArtVgLottieRenderer::renderShapeWithClips(ArtVgTask * t)
{
    struct mpp_buf * target = currentTargetBuf();
    if(!target) return true;

    RenderRegion r = region(t);
    if(r.w <= 0 || r.h <= 0) return true;
    bool need_mask = !t->clip_tasks.empty();

    int tx = comp_.offsetX();
    int ty = comp_.offsetY();
    int tw = comp_.active() ? comp_.surfaceWidth() : (int)target_w_;
    int th = comp_.active() ? comp_.surfaceHeight() : (int)target_h_;
    bool a8 = comp_.active() && comp_.surfaceIsA8();

    int pad = need_mask ? 1 : 0;
    artvg_lottie::CropBox box;
    if(!artvg_lottie::crop_box(r, tx, ty, tw, th, pad, false, RenderRegion{0, 0, 0, 0},
                               &box)) return true;
    int x0 = box.x;
    int y0 = box.y;
    int w = box.w;
    int h = box.h;

    struct mpp_buf * clip_mask = nullptr;
    if(need_mask) {
        if(clip_group_valid_ && !clipMaskMatches(t, tx, ty, tw, th)) {
            if(!flushClipGroup()) return false;
        }
        if(!buildClipMask(t, tx, ty, tw, th, &clip_mask)) return false;
    }
    if(need_mask && clip_mask && !a8 && clip_group_enabled_) {
        return clipGroupAppend(t, target, clip_mask, tx, ty, tw, th, box);
    }
    if(clip_group_valid_ && !flushClipGroup()) return false;

    if(clip_mask) {
        int mx1 = clip_mask_x_ + clip_mask_w_;
        int my1 = clip_mask_y_ + clip_mask_h_;
        int ix1 = x0 + w < mx1 ? x0 + w : mx1;
        int iy1 = y0 + h < my1 ? y0 + h : my1;
        if(x0 < clip_mask_x_) x0 = clip_mask_x_;
        if(y0 < clip_mask_y_) y0 = clip_mask_y_;
        w = ix1 - x0;
        h = iy1 - y0;
        if(w <= 0 || h <= 0) return true;
    }

    struct mpp_buf * tex = a8 ?
        surfaces_.acquire(vg_, artvg_lottie::SurfacePool::Slot::ClipTexA8, w, h, MPP_FMT_A8) :
        surfaces_.acquire(vg_, artvg_lottie::SurfacePool::Slot::ClipTexArgb, w, h,
                          MPP_FMT_ARGB_8888);
    if(!tex) return false;

    uint8_t out_premul = (target == &target_buf_) ? 1 : 0;

    ArtVgPaint * paints[2] = { &t->fill, &t->stroke };
    int first_idx = t->stroke_first ? 1 : 0;
    for(int i = 0; i < 2; i++) {
        ArtVgPaint * p = paints[i ^ first_idx];
        if(!p->path) continue;
        if(artvg_clear(vg_, tex, 0) != ARTVG_SUCCESS) return false;
        if(!renderPaintHw(t, *p, tex, tx + x0, ty + y0, w, h, a8)) return false;
        if(!artvg_lottie::blit_cropped(vg_, tex, 0, 0, w, h, target, x0, y0, clip_mask,
                                       255, out_premul, ARTVG_BLEND_SRC_OVER,
                                       x0 - clip_mask_x_, y0 - clip_mask_y_)) return false;
    }

    hw_commands_ = true;
    return true;
}

bool ArtVgLottieRenderer::clipGroupAppend(ArtVgTask * t, struct mpp_buf * target,
                                          struct mpp_buf * mask, int tx, int ty,
                                          int tw, int th,
                                          const artvg_lottie::CropBox & box)
{
    if(clip_group_valid_ &&
       (clip_group_target_ != target || clip_group_mask_ != mask ||
        clip_group_epoch_ != clip_mask_epoch_ || clip_group_tx_ != tx ||
        clip_group_ty_ != ty || clip_group_tw_ != tw || clip_group_th_ != th)) {
        if(!flushClipGroup()) return false;
    }

    if(!clip_group_valid_) {
        struct mpp_buf * group = surfaces_.acquire(
            vg_, artvg_lottie::SurfacePool::Slot::ClipGroupArgb, tw, th, MPP_FMT_ARGB_8888);
        if(!group) return false;
        clip_group_valid_ = true;
        clip_group_buf_ = group;
        clip_group_mask_ = mask;
        clip_group_target_ = target;
        clip_group_epoch_ = clip_mask_epoch_;
        clip_group_tx_ = tx;
        clip_group_ty_ = ty;
        clip_group_tw_ = tw;
        clip_group_th_ = th;
        clip_group_x0_ = clip_group_y0_ = INT_MAX;
        clip_group_x1_ = clip_group_y1_ = INT_MIN;
    }

    clip_group_tasks_.push_back({t, box});

    if(box.x < clip_group_x0_) clip_group_x0_ = box.x;
    if(box.y < clip_group_y0_) clip_group_y0_ = box.y;
    if(box.x + box.w > clip_group_x1_) clip_group_x1_ = box.x + box.w;
    if(box.y + box.h > clip_group_y1_) clip_group_y1_ = box.y + box.h;

    hw_commands_ = true;
    return true;
}

bool ArtVgLottieRenderer::flushClipGroup()
{
    if(!clip_group_valid_) return true;

    bool ok = true;
    int x0 = clip_group_x0_;
    int y0 = clip_group_y0_;
    int x1 = clip_group_x1_;
    int y1 = clip_group_y1_;
    if(x1 > x0 && y1 > y0) {
        struct mpp_buf clear_buf = *clip_group_buf_;
        clear_buf.crop_en = 1;
        clear_buf.crop.x = x0;
        clear_buf.crop.y = y0;
        clear_buf.crop.width = x1 - x0;
        clear_buf.crop.height = y1 - y0;
        ok = artvg_clear(vg_, &clear_buf, 0) == ARTVG_SUCCESS;

        bool saved_rect_clip = rect_clip_valid_;
        rect_clip_valid_ = false;
        for(size_t i = 0; ok && i < clip_group_tasks_.size(); i++) {
            ArtVgTask * t = clip_group_tasks_[i].task;
            ArtVgPaint * paints[2] = { &t->fill, &t->stroke };
            int first_idx = t->stroke_first ? 1 : 0;
            for(int k = 0; k < 2 && ok; k++) {
                ArtVgPaint * p = paints[k ^ first_idx];
                if(!p->path) continue;
                ok = renderPaintHw(t, *p, clip_group_buf_, clip_group_tx_, clip_group_ty_,
                                   clip_group_tw_, clip_group_th_, false);
            }
        }
        rect_clip_valid_ = saved_rect_clip;

        if(ok) {
            int bx0 = x0, by0 = y0, bx1 = x1, by1 = y1;
            int mx1 = clip_mask_x_ + clip_mask_w_;
            int my1 = clip_mask_y_ + clip_mask_h_;
            if(bx0 < clip_mask_x_) bx0 = clip_mask_x_;
            if(by0 < clip_mask_y_) by0 = clip_mask_y_;
            if(bx1 > mx1) bx1 = mx1;
            if(by1 > my1) by1 = my1;
            if(bx1 > bx0 && by1 > by0) {
                uint8_t out_premul = (clip_group_target_ == &target_buf_) ? 1 : 0;
                ok = artvg_lottie::blit_cropped(vg_, clip_group_buf_, bx0, by0,
                                                bx1 - bx0, by1 - by0, clip_group_target_,
                                                bx0, by0, clip_group_mask_, 255, out_premul,
                                                ARTVG_BLEND_SRC_OVER,
                                                bx0 - clip_mask_x_, by0 - clip_mask_y_);
                if(ok) {
                    hw_commands_ = true;
                }
            }
        }
    }
    resetClipGroup();
    return ok;
}

void ArtVgLottieRenderer::resetClipGroup()
{
    clip_group_valid_ = false;
    clip_group_tasks_.clear();
    clip_group_buf_ = nullptr;
    clip_group_mask_ = nullptr;
    clip_group_target_ = nullptr;
}

bool ArtVgLottieRenderer::foldRectClips(const ArtVgTask * t)
{
    if(t->clip_tasks.empty()) return false;

    float ix0 = -FLT_MAX, iy0 = -FLT_MAX, ix1 = FLT_MAX, iy1 = FLT_MAX;
    for(ArtVgTask * clip : t->clip_tasks) {
        if(!clip->rshape) return false;
        float rx1, ry1, rx2, ry2;
        if(!artvg_lottie::rect_path(*clip->rshape, &rx1, &ry1, &rx2, &ry2)) return false;

        const float cx[4] = {rx1, rx2, rx2, rx1};
        const float cy[4] = {ry1, ry1, ry2, ry2};
        float dx[4], dy[4];
        for(int i = 0; i < 4; i++) {
            artvg_lottie::transform_point(clip->transform, cx[i], cy[i], &dx[i], &dy[i]);
        }
        for(int i = 0; i < 4; i++) {
            int j = (i + 1) & 3;
            if(fabsf(dx[j] - dx[i]) > 1e-3f && fabsf(dy[j] - dy[i]) > 1e-3f) return false;
        }

        float bx0 = dx[0], bx1 = dx[0], by0 = dy[0], by1 = dy[0];
        for(int i = 1; i < 4; i++) {
            if(dx[i] < bx0) bx0 = dx[i];
            if(dx[i] > bx1) bx1 = dx[i];
            if(dy[i] < by0) by0 = dy[i];
            if(dy[i] > by1) by1 = dy[i];
        }
        if(bx0 > ix0) ix0 = bx0;
        if(by0 > iy0) iy0 = by0;
        if(bx1 < ix1) ix1 = bx1;
        if(by1 < iy1) iy1 = by1;
    }
    if(ix1 <= ix0 || iy1 <= iy0) return false;

    int x0 = (int)lroundf(ix0);
    int y0 = (int)lroundf(iy0);
    int x1 = (int)lroundf(ix1);
    int y1 = (int)lroundf(iy1);
    if(x1 <= x0 || y1 <= y0) return false;

    rect_clip_.x = x0;
    rect_clip_.y = y0;
    rect_clip_.w = x1 - x0;
    rect_clip_.h = y1 - y0;
    rect_clip_valid_ = true;
    return true;
}

bool ArtVgLottieRenderer::clampRectClip(artvg_lottie::CropBox * box, int tx, int ty) const
{
    if(!rect_clip_valid_) return true;
    int x0 = rect_clip_.x - tx;
    int y0 = rect_clip_.y - ty;
    int x1 = x0 + rect_clip_.w;
    int y1 = y0 + rect_clip_.h;
    if(box->x < x0) {
        box->w -= x0 - box->x;
        box->x = x0;
    }
    if(box->y < y0) {
        box->h -= y0 - box->y;
        box->y = y0;
    }
    if(box->x + box->w > x1) box->w = x1 - box->x;
    if(box->y + box->h > y1) box->h = y1 - box->y;
    return box->w > 0 && box->h > 0;
}

bool ArtVgLottieRenderer::renderShape(RenderData data)
{
    ArtVgTask * t = getTask(data);
    if(!t) return false;

    markRendered(t);
    t->blend = blend_;

    if(!hwActive() || !t->hw) {
        if(!ensureSwData(t)) return false;
        sw_->blend(t->blend);
        bool ok = sw_->renderShape(t->sw_data);
        t->sw_rendered = true;
        addDirtyRegion(sw_->region(t->sw_data));
        return ok;
    }

    logShapeOp(t);

    rect_clip_valid_ = false;
    bool folded = crop_paths_ && foldRectClips(t);
    bool use_clips = crop_paths_ && !folded && !t->clip_tasks.empty();
    if(clip_group_valid_ && !use_clips) {
        if(!flushClipGroup()) {
            rect_clip_valid_ = false;
            fallbackToCpuFrame("draw");
            return t->sw_rendered;
        }
    }
    bool ok = use_clips ? renderShapeWithClips(t) : renderPaintsHw(t);
    rect_clip_valid_ = false;
    if(ok) return true;

    fallbackToCpuFrame("draw");
    return t->sw_rendered;
}

bool ArtVgLottieRenderer::renderImage(RenderData data)
{
    ArtVgTask * t = getTask(data);
    if(!t || !t->sw_data) return false;
    bool ok = sw_->renderImage(t->sw_data);
    addDirtyRegion(sw_->region(t->sw_data));
    return ok;
}

bool ArtVgLottieRenderer::postRender()
{
    if(frame_hw_) {
        if(!flushClipGroup()) {
            fallbackToCpuFrame("draw");
            sw_->postRender();
            return true;
        }
        artvg_error_t err = artvg_flush(vg_);
        if(err != ARTVG_SUCCESS) {
            handleHwFailure("frame-flush");
        }
        else {
            flushed_ = true;
        }
    }
    sw_->postRender();
    return true;
}

bool ArtVgLottieRenderer::sync()
{
    bool ok = true;

    if(frame_hw_ && frame_started_) {
        if(!flushed_) {
            artvg_error_t err = artvg_flush(vg_);
            if(err != ARTVG_SUCCESS) {
                ok = false;
                handleHwFailure("frame-flush");
            }
            else {
                flushed_ = true;
            }
        }
        if(frame_hw_ && (hw_commands_ || flushed_)) {
            artvg_error_t err = artvg_wait_finish(vg_);
            if(err != ARTVG_SUCCESS) {
                ok = false;
                handleHwFailure("frame-wait");
            }
            else {
                invalidateTarget();
            }
        }
    }

    if(!frame_hw_) {
        sw_->sync();
        flushDirty();
    }

    resetClipGroup();
    resetComposite();
    frame_started_ = false;
    hw_commands_ = false;
    flushed_ = false;

    if(max_frame_ms_ && frame_hw_ && frame_start_us_) {
        uint64_t dur_us = prof_now_us() - frame_start_us_;
        total_frames_++;
        if(dur_us > (uint64_t)max_frame_ms_ * 1000ull) slow_frames_++;
        if(total_frames_ >= 30) {
            if(slow_frames_ * 2 > total_frames_) {
                artvg_lottie::log("slow-frame asset=%s slow=%llu/%llu limit=%u ms",
                                 assetLabel(), (unsigned long long)slow_frames_,
                                 (unsigned long long)total_frames_,
                                 (unsigned)max_frame_ms_);
                fallbackAsset("slow-frame");
            }
            slow_frames_ = 0;
            total_frames_ = 0;
        }
    }

    frames_++;
    if(frames_ == 1 || frames_ % 60 == 0) logFrameSummary();

    if(close_hw_pending_) closeHwContext();
    return ok;
}

bool ArtVgLottieRenderer::clear()
{
    for(ArtVgTask * t : rendered_) t->sw_rendered = false;
    rendered_.clear();
    prepared_.clear();
    ops_.clear();
    resetClipGroup();
    resetComposite();
    if(sw_) sw_->clear();
    frame_hw_ = false;
    frame_started_ = false;
    hw_commands_ = false;
    flushed_ = false;
    return true;
}

RenderRegion ArtVgLottieRenderer::region(RenderData data)
{
    ArtVgTask * t = getTask(data);
    if(!t) return {0, 0, 0, 0};
    if(!hwActive() || !t->hw) {
        return t->sw_data ? sw_->region(t->sw_data) : RenderRegion{0, 0, 0, 0};
    }

    artvg_lottie::PaintBuilder paint(vg_);
    RenderRegion r = paint.region(t, t->fill, target_w_, target_h_);
    RenderRegion s = paint.region(t, t->stroke, target_w_, target_h_);
    if(s.w > 0 && s.h > 0) {
        if(r.w > 0 && r.h > 0) {
            int x1 = r.x < s.x ? r.x : s.x;
            int y1 = r.y < s.y ? r.y : s.y;
            int x2 = (r.x + r.w) > (s.x + s.w) ? (r.x + r.w) : (s.x + s.w);
            int y2 = (r.y + r.h) > (s.y + s.h) ? (r.y + r.h) : (s.y + s.h);
            r.x = x1;
            r.y = y1;
            r.w = x2 - x1;
            r.h = y2 - y1;
        }
        else {
            r = s;
        }
    }

    if(t->vp_clipped) r = artvg_lottie::intersect_region(r, t->vp_clip);
    return r;
}

RenderRegion ArtVgLottieRenderer::viewport()
{
    return vp_;
}

bool ArtVgLottieRenderer::viewport(const RenderRegion & vp)
{
    vp_ = vp;
    return sw_ ? sw_->viewport(vp) : false;
}

bool ArtVgLottieRenderer::blend(BlendMethod method)
{
    blend_ = method;
    if(method != BlendMethod::Normal && hwActive()) fallbackToCpuFrame("blend");
    return sw_ ? sw_->blend(method) : false;
}

ColorSpace ArtVgLottieRenderer::colorSpace()
{
    return sw_ ? sw_->colorSpace() : ColorSpace::Unsupported;
}

const RenderSurface * ArtVgLottieRenderer::mainSurface()
{
    return sw_ ? sw_->mainSurface() : nullptr;
}

RenderCompositor * ArtVgLottieRenderer::target(const RenderRegion & region, ColorSpace cs)
{
    if(hwActive()) {
        const char * reason = "composite";
        if(!flushClipGroup()) {
            fallbackToCpuFrame("draw");
            return sw_ ? sw_->target(region, cs) : nullptr;
        }
        RenderCompositor * cmp = comp_.begin(vg_, region, cs, &reason);
        if(cmp) {
            hw_commands_ = true;
            logTargetOp(cmp, region, cs);
            return cmp;
        }
        fallbackToCpuFrame(reason);
    }
    if(!hwActive() && target_data_ && target_w_ > 0 && target_h_ > 0) {
        addDirtyRect(0, 0, (int)target_w_ - 1, (int)target_h_ - 1);
    }
    return sw_ ? sw_->target(region, cs) : nullptr;
}

bool ArtVgLottieRenderer::beginComposite(RenderCompositor * cmp, CompositeMethod method,
                                         uint8_t opacity)
{
    if(comp_.isOurs(cmp)) {
        if(!hwActive()) {
            return sw_ ? sw_->beginComposite(comp_.swCompositor(cmp), method, opacity) : false;
        }

        logBeginOp(cmp, method, opacity);

        const char * reason = "composite";
        if(comp_.setMethod(vg_, cmp, method, opacity, &reason)) {
            if(method != CompositeMethod::None) hw_commands_ = true;
            return true;
        }

        fallbackToCpuFrame(reason);
        return true;
    }
    return sw_ ? sw_->beginComposite(cmp, method, opacity) : false;
}

bool ArtVgLottieRenderer::endComposite(RenderCompositor * cmp)
{
    if(comp_.isOurs(cmp)) {
        if(!hwActive()) {
            return sw_ ? sw_->endComposite(comp_.swCompositor(cmp)) : false;
        }
        if(!flushClipGroup()) {
            fallbackToCpuFrame("draw");
            return sw_ ? sw_->endComposite(comp_.swCompositor(cmp)) : false;
        }

        logEndOp(cmp);
        const char * reason = "composite";
        if(comp_.end(vg_, cmp, &reason)) {
            hw_commands_ = true;
            return true;
        }
        artvg_lottie::log("composite end failed: %s", reason);
        fallbackToCpuFrame(reason);
        return true;
    }
    return sw_ ? sw_->endComposite(cmp) : false;
}

bool ArtVgLottieRenderer::prepare(RenderEffect * effect)
{
    if(hwActive()) fallbackToCpuFrame("effect");
    return sw_ ? sw_->prepare(effect) : false;
}

bool ArtVgLottieRenderer::effect(RenderCompositor * cmp, const RenderEffect * effect)
{
    if(hwActive()) fallbackToCpuFrame("effect");
    return sw_ ? sw_->effect(cmp, effect) : false;
}

void ArtVgLottieRenderer::engineLabel(const char * label)
{
    fallback_.reset();
    target_cpu_reason_ = nullptr;
    if(!hw_failed_) {
        cpu_only_ = false;
        cpu_only_reason_ = "poison";
    }
    invalidateClipMask();

    if(!hw_target_ && !forced_cpu_ && !hw_failed_ && target_data_ && target_fd_ > 0) {
        hw_target_ = selectHwTarget(target_fd_);
    }

    if(!label) {
        asset_name_[0] = '\0';
        return;
    }
    strncpy(asset_name_, label, sizeof(asset_name_) - 1);
    asset_name_[sizeof(asset_name_) - 1] = '\0';

    if(forced_cpu_ || cpu_only_) return;
    if(assetInCpuList(asset_name_)) {
        cpu_only_ = true;
        cpu_only_reason_ = "cpu-only";
        fallbackAsset("cpu-only");
    }
    else if(poisonHit(asset_name_)) {
        cpu_only_ = true;
        cpu_only_reason_ = "poison";
    }
}

void ArtVgLottieRenderer::sourceFeatures(uint32_t features)
{
    if(forced_cpu_) return;
    if(features & SOURCE_FEATURE_TEXT_LAYER) fallbackAsset("text-layer");
    if(features & SOURCE_FEATURE_IMAGE_LAYER) fallbackAsset("image-layer");
}

void ArtVgLottieRenderer::dispose(RenderData data)
{
    ArtVgTask * t = getTask(data);
    if(!t) return;

    if(t->sw_data && sw_) sw_->dispose(t->sw_data);
    freePaths(t);

    for(ArtVgTask * other : tasks_) {
        if(other == t) continue;
        for(auto it = other->clip_tasks.begin(); it != other->clip_tasks.end();) {
            if(*it == t) it = other->clip_tasks.erase(it);
            else ++it;
        }
    }

    forgetTask(t);
    delete t;
}

static RenderMethod * artvg_lottie_engine_gen(void)
{
    ArtVgLottieRenderer * engine = new ArtVgLottieRenderer;
    if(!engine->valid()) {
        delete engine;
        return nullptr;
    }
    return engine;
}

extern "C" void lv_artvg_lottie_engine_register(void)
{
    static bool registered = false;
    if(registered) return;
    registered = true;

    tvgSetRenderEngineFactory(artvg_lottie_engine_gen);

    const char * forced = getenv("LV_ARTVG_SW_LOTTIE");
    if(forced && forced[0]) artvg_lottie::log("engine=cpu (forced by LV_ARTVG_SW_LOTTIE)");
    else artvg_lottie::log("engine=artvg");
}

#endif
